// core.c – The platform entry points of caznic/core.h: boot (PLAN §3.7) and the control and io step functions
// (PLAN §3.4). Each step only calls service and graph step functions in a fixed order.
#include "caznic/core.h"

#include <stdio.h>
#include <string.h>

#include "base/events.h"
#include "base/json.h"
#include "base/log.h"
#include "driver/drv_registry.h"
#include "graph/catalog.h"
#include "graph/iosched.h"
#include "graph/runtime.h"
#include "nodes/nodes.h"
#include "services/battery.h"
#include "services/brush.h"
#include "services/buttons.h"
#include "services/i2cbus.h"
#include "services/leds.h"
#include "services/motor.h"
#include "services/ntc.h"
#include "services/rails.h"
#include "services/safety.h"
#include "services/statled.h"
#include "system/core_state.h"

enum { kBootProblems = 8 };

static const char kEmptyConfig[] = "{\"caznic\":1,\"id\":\"empty\",\"name\":\"Empty\",\"nodes\":[],\"links\":[]}";

static core_platform_t m_platform;
static char            m_bootNote[kBootNoteMax];
static uint32_t        m_busRailGen;  // 3V3_EXT generation the I2C devices were set up for

const core_platform_t * corePlatform( void ) { return &m_platform; }

const char * coreBootNote( void ) { return m_bootNote; }

void coreSetBootNote( const char * t_note ) { strCopy( m_bootNote, sizeof m_bootNote, t_note ? t_note : "" ); }

// Services in dependency order; 3V3_EXT stays on while the device is awake (the over-current alert needs it).
static void initServices( void ) {

  railsInit();
  safetyInit();
  i2cbusInit();
  batteryInit();
  ntcInit();
  buttonsInit();
  ledsInit();
  statledInit();
  motorInit();
  brushInit();
  railsHold( RAIL_3V3_EXT );
  halDelayMs( kRailSettleMs );
  m_busRailGen = railsGeneration( RAIL_3V3_EXT );
}

// Native node types and bundled drivers; a driver that fails to load is skipped and logged (PLAN §3.7 step 7).
static void initCatalog( void ) {

  problem_t  items[kBootProblems];
  problems_t problems;
  problemsInit( &problems, items, kBootProblems );
  catalogInit();
  nodesRegister( &problems );
  drvRegistryInit();
  drvRegistryLoadBundled( m_platform.drivers, m_platform.driverCount, &problems );
  for ( uint16_t k = 0; k < problems.count; ++k ) {

    logWrite( HAL_LOG_ERROR, "Boot: %s %s", items[k].path, items[k].msg );
  }
}

// The factory configuration, else an empty graph (PLAN §3.7 step 8). Returns ERR_OK if the default loaded.
err_t coreLoadFallback( const char * t_why ) {

  problem_t  items[kBootProblems];
  problems_t problems;
  uint32_t   gen;
  problemsInit( &problems, items, kBootProblems );
  const core_file_t * def = m_platform.defaultConfig;
  err_t               err = def && def->len ? runtimeLoadText( def->text, def->len, &problems, &gen ) : ERR_NOT_FOUND;
  if ( ERR_OK != err ) {

    char note[kBootNoteMax];
    snprintf( note, sizeof note, "%s%sthe built-in default configuration did not load (%s)", t_why ? t_why : "",
              t_why ? "; " : "", problems.count ? items[0].msg : errName( err ) );
    coreSetBootNote( note );
    logWrite( HAL_LOG_ERROR, "%s", note );
    runtimeLoadText( kEmptyConfig, sizeof kEmptyConfig - 1, &problems, &gen );
  }
  else if ( t_why ) {

    coreSetBootNote( t_why );
  }
  return err;
}

err_t coreInit( const core_platform_t * t_platform ) {

  m_platform = *t_platform;
  m_bootNote[0] = 0;
  jsonInit();
  eventsInit();
  logInit();
  initServices();
  initCatalog();
  runtimeInit();
  ioschedReset();
  coreLoadFallback( NULL );
  hal_button_t btn;
  if ( HAL_WAKE_BUTTON == halWakeCause( &btn ) ) {

    buttonsWake( btn );  // the press that woke the device counts (PLAN §3.7 step 10)
  }
  safetyBootDone();
  logWrite( HAL_LOG_INFO, "CaznicOS %s started", m_platform.fwVersion ? m_platform.fwVersion : "" );
  return ERR_OK;
}

void coreShutdown( void ) {

  runtimeShutdown();
  catalogShutdown();
  drvRegistryInit();
  motorInit();
  brushInit();
  railsInit();
}

// ---------------------------------------------------------------- step functions

void controlStep( void ) {

  safetyControlAlive();
  buttonsStep();
  runtimeTick();
  motorStep();
  brushStep();
  statledStep();
}

// After 3V3_EXT was off (load-switch fault, reset) the bus and every device on it start over.
static void checkBusPower( void ) {

  uint32_t gen = railsGeneration( RAIL_3V3_EXT );
  if ( gen == m_busRailGen || railsOnForMs( RAIL_3V3_EXT ) < kRailSettleMs ) {

    return;
  }
  m_busRailGen = gen;
  i2cbusRecover();
  ioschedRestartAll();
}

void ioStep( void ) {

  checkBusPower();
  batteryStep();
  ntcStep();
  ioschedStep();
  ledsStep();
}
