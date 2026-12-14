// device.c – Platform description, safe mode, boot note, settings, deferred reboot / sleep and the sleep timer
// (PLAN §3.7, §3.9). Runs in the link task except deviceInit and deviceLoadSettings (boot).
#include "link/device.h"

#include <string.h>

#include "base/log.h"
#include "driver/drv_code.h"
#include "graph/iosched.h"
#include "graph/menu.h"
#include "link/setvals.h"
#include "services/battery.h"
#include "services/brush.h"
#include "services/buttons.h"
#include "services/kvstore.h"
#include "services/motor.h"
#include "services/rails.h"
#include "services/safety.h"

enum {
  kRequestMaxWaitMs = 500,     // a reboot waits at most this long for the response to leave
  kHoldMaxWaitMs    = 200,     // … and for the io task to send the actuators' safe bytes
  kBleHoldMs        = 2000,    // ble.mode "button": PLUS and MINUS held together this long …
  kBleWindowMs      = 120000,  // … make the device visible over Bluetooth for this long
};

typedef enum { REQ_NONE = 0, REQ_RESET, REQ_SLEEP } request_t;

static core_platform_t m_platform;
static bool            m_safeMode;
static char            m_bootNote[kBootNoteMax];
static settings_t      m_settings;
static uint8_t         m_request;
static hal_reset_t     m_resetMode;
static uint32_t        m_requestAtMs;
static uint32_t        m_activityMs;
static bool            m_bootCleared;
static uint32_t        m_bleHeldSinceMs;
static uint32_t        m_bleVisibleUntilMs;

void deviceInit( const core_platform_t * t_platform ) {

  m_platform    = *t_platform;
  m_safeMode    = false;
  m_bootNote[0] = 0;
  m_request     = REQ_NONE;
  m_activityMs  = halNowMs();
  m_bootCleared = false;
  m_bleHeldSinceMs    = 0;  // the simulator and the tests boot again in one process
  m_bleVisibleUntilMs = 0;
  storageSettingsDefaults( &m_settings );
}

const core_platform_t * devicePlatform( void ) { return &m_platform; }

bool deviceSafeMode( void ) { return m_safeMode; }

void deviceSetSafeMode( bool t_on ) { m_safeMode = t_on; }

const char * deviceBootNote( void ) { return m_bootNote; }

void deviceSetBootNote( const char * t_note ) { strCopy( m_bootNote, sizeof m_bootNote, t_note ? t_note : "" ); }

const settings_t * deviceSettings( void ) { return &m_settings; }

static void applySettings( void ) {

  safety_limits_t l = { .currentA = m_settings.currentA,
                        .peakA    = m_settings.peakA,
                        .peakMs   = m_settings.peakMs,
                        .cells    = m_settings.cells,
                        .cellMinV = m_settings.cellMinV,
                        .ntcMaxC  = m_settings.ntcMaxC };
  safetySetLimits( &l );
}

void deviceLoadSettings( void ) {

  err_t err = storageSettingsLoad( &m_settings );
  if ( ERR_OK != err && ERR_NOT_FOUND != err ) {

    logWrite( HAL_LOG_WARN, "Settings could not be read (%s); using the factory settings", errName( err ) );
  }
  applySettings();
}

err_t deviceUpdateSettings( const cJSON * t_patch, char * t_msg, size_t t_size ) {

  err_t err = storageSettingsPatch( &m_settings, t_patch, t_msg, t_size );
  if ( ERR_OK != err ) {

    return err;
  }
  applySettings();
  err = storageSettingsSave( &m_settings );
  if ( ERR_OK != err ) {

    strCopy( t_msg, t_size, "The settings apply now but could not be stored" );
    return ERR_STORAGE;
  }
  return ERR_OK;
}

void deviceRequestReset( hal_reset_t t_mode ) {

  m_request     = REQ_RESET;
  m_resetMode   = t_mode;
  m_requestAtMs = halNowMs();
}

void deviceRequestSleep( void ) {

  m_request     = REQ_SLEEP;
  m_requestAtMs = halNowMs();
}

void deviceNoteActivity( void ) { m_activityMs = halNowMs(); }

// Deep sleep: everything off first; waking is a normal boot (PLAN §3.9).
static void enterSleep( void ) {

  logWrite( HAL_LOG_INFO, "Going to sleep" );
  halOutputsKill();
  setvalsFlush();
  kvstoreFlush();  // the stores of code packages (M23)
  batteryShutdown();
  railsInit();  // all rails off
  halStatLed( false );
  halSleep();
}

static bool idleLongEnough( uint32_t t_now ) {

  uint32_t limitMs = m_settings.sleepAfterMin * 60000u;
  uint32_t last    = m_activityMs;
  uint32_t button  = buttonsLastChangeMs();
  last             = (int32_t)( button - last ) > 0 ? button : last;
  if ( MOTOR_OFF != motorState() || brushOn() ) {

    m_activityMs = t_now;
    return false;
  }
  return limitMs && t_now - last >= limitMs;
}

// Sleep and resets first hold the actuators (safety sends their safe bytes in the io task), then wait for the response
// to leave. Neither wait blocks: the simulator steps all tasks in one loop.
static void runRequest( uint32_t t_now, bool t_txIdle ) {

  if ( REQ_NONE == m_request ) {

    return;
  }
  safetySetShutdown( true );
  bool waited = t_now - m_requestAtMs >= kHoldMaxWaitMs;
  bool held   = ioschedActuatorsHeld() && !drvCodeActuatorStopping();
  if ( ( !held && !waited ) || ( !t_txIdle && t_now - m_requestAtMs < kRequestMaxWaitMs ) ) {

    return;
  }
  request_t req = (request_t)m_request;
  m_request     = REQ_NONE;
  if ( REQ_SLEEP == req ) {

    enterSleep();
    safetySetShutdown( false );  // still awake: the host has no wake source
    return;
  }
  halOutputsKill();
  setvalsFlush();
  kvstoreFlush();
  halReset( m_resetMode );
  safetySetShutdown( false );  // the simulator reboots by itself
}

// ble.mode → visibility. "button": holding PLUS and MINUS (not TRIG) for kBleHoldMs opens a kBleWindowMs window, unless
// the chord is the device menu's (a display it can open on is there): then its "Bluetooth visible" row opens it.
static hal_ble_t bleState( uint32_t t_now ) {

  bool combo = buttonDown( BTN_PLUS ) && buttonDown( BTN_MINUS ) && !buttonDown( BTN_TRIG ) && !menuHasChord();
  m_bleHeldSinceMs = !combo ? 0 : m_bleHeldSinceMs ? m_bleHeldSinceMs : ( t_now ? t_now : 1 );
  if ( menuTakeBluetooth() || ( m_bleHeldSinceMs && t_now - m_bleHeldSinceMs >= kBleHoldMs ) ) {

    m_bleVisibleUntilMs = t_now + kBleWindowMs;
  }
  hal_ble_t state = HAL_BLE_VISIBLE;
  if ( BLE_MODE_OFF == m_settings.bleMode ) {

    state = HAL_BLE_OFF;
  } else if ( BLE_MODE_BUTTON == m_settings.bleMode ) {

    state = m_bleVisibleUntilMs && (int32_t)( m_bleVisibleUntilMs - t_now ) > 0 ? HAL_BLE_VISIBLE : HAL_BLE_HIDDEN;
  }
  menuSetBluetooth( BLE_MODE_BUTTON == m_settings.bleMode, HAL_BLE_VISIBLE == state );
  return state;
}

void deviceStep( bool t_txIdle ) {

  uint32_t now = halNowMs();
  halBleSet( m_settings.name, bleState( now ) );
  if ( !m_bootCleared && now >= kBootCounterClearMs ) {

    m_bootCleared = true;
    halBootCounterSet( 0 );
  }
  runRequest( now, t_txIdle );
  if ( REQ_NONE == m_request && idleLongEnough( now ) ) {

    m_activityMs = now;  // asked once; the platform may not sleep (host without a wake source)
    deviceRequestSleep();
  }
}
