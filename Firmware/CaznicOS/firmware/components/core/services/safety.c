// safety.c – The safety layer. The ISR (halFaultSetHandler) has already cut MOT_EN and BRUSH_EN when it runs; here
// the source is named afterwards: INA237 DIAG_ALRT first, then the rails are switched off one by one (5V_EXT, then
// 3V3_EXT) until the fault line releases. Soft faults leave the motor its coast-down; hard faults cut immediately.
#include "services/safety.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "base/events.h"
#include "base/log.h"
#include "hal/hal.h"
#include "services/battery.h"
#include "services/buttons.h"
#include "services/motor.h"
#include "services/ntc.h"
#include "services/rails.h"

#define FAULT_BIT( t_f ) ( 1u << ( t_f ) )

static const uint32_t kHardFaults = FAULT_BIT( FAULT_OVERCURRENT ) | FAULT_BIT( FAULT_RAIL_3V3 ) |
                                    FAULT_BIT( FAULT_RAIL_5V ) | FAULT_BIT( FAULT_POWER ) | FAULT_BIT( FAULT_STALL );

static const char * const kFaultNames[FAULT_COUNT] = { "overcurrent", "undervoltage", "overtemp",
                                                       "overtemp_board", "rail_3v3", "rail_5v",
                                                       "power_fault", "stall", "no_current_sense" };

typedef enum { PROBE_IDLE = 0, PROBE_OUTPUTS, PROBE_5V, PROBE_3V3 } probe_t;

static volatile uint32_t m_faults;
static volatile bool     m_isrFlag;
static volatile bool     m_isrLow;  // the line's level when the ISR ran (false: the pulse was already over)
static volatile uint32_t m_aliveMs;
static volatile bool     m_aliveSeen;
static bool              m_stopped;
static bool              m_bootInhibit;
static bool              m_preview;
static bool              m_armed;
static bool              m_menu;
static bool              m_linked;
static bool              m_unattended;  // the preview's controlling app is gone (it reverts soon)
static volatile bool     m_shutdown;
static bool              m_lineLow;
static safety_limits_t   m_limits;
static uint32_t          m_underSinceMs;
static uint32_t          m_overSinceMs;  // averaged current above the current limit since (0 = not above)
static uint32_t          m_poweredAtMs;  // last switch-on of the motor: the sense timeout starts no earlier
static bool              m_wasPowered;
static uint32_t          m_heldSinceMs;
static bool              m_heldFired;
static probe_t           m_probe;
static uint32_t          m_probeAtMs;

// ISR context: outputs are already off.
static void onFaultIsr( bool t_low ) {

  m_isrLow  = t_low;
  m_isrFlag = true;
}

static void postInhibit( bool t_before ) {

  if ( t_before != safetyInhibited() ) {

    eventsPost( EVT_SAFETY, "inhibit", NULL, safetyInhibited(), 0 );
  }
}

// Every change of the arm goes out as the `armed` event (and telemetry's safety.armed), so the app asks again.
static void setArmed( bool t_armed ) {

  bool before = safetyInhibited();
  if ( m_armed != t_armed ) {

    m_armed = t_armed;
    eventsPost( EVT_SAFETY, "armed", NULL, t_armed, 0 );
  }
  postInhibit( before );
}

static void raise( safety_fault_t t_f ) {

  if ( FAULT_BIT( t_f ) & kHardFaults ) {

    halOutputsKill();
    setArmed( false );  // a latched fault ends the arm: after safety.reset a person arms again
  }
  if ( m_faults & FAULT_BIT( t_f ) ) {

    return;
  }
  halCriticalEnter();
  m_faults |= FAULT_BIT( t_f );
  halCriticalExit();
  eventsPost( EVT_SAFETY, "fault", kFaultNames[t_f], 1, 0 );
  logWrite( HAL_LOG_WARN, "Safety fault: %s", kFaultNames[t_f] );
}

static void clear( safety_fault_t t_f ) {

  if ( !( m_faults & FAULT_BIT( t_f ) ) ) {

    return;
  }
  halCriticalEnter();
  m_faults &= ~FAULT_BIT( t_f );
  halCriticalExit();
  eventsPost( EVT_SAFETY, "cleared", kFaultNames[t_f], 0, 0 );
  logWrite( HAL_LOG_INFO, "Safety fault cleared: %s", kFaultNames[t_f] );
}

void safetyInit( void ) {

  m_faults      = 0;
  m_isrFlag     = false;
  m_isrLow      = false;
  m_aliveSeen   = false;
  m_stopped     = false;
  m_bootInhibit = true;
  m_preview     = false;
  m_armed       = false;
  m_menu        = false;
  m_linked      = false;
  m_unattended  = false;
  m_shutdown    = false;
  m_lineLow     = false;
  m_underSinceMs = 0;
  m_overSinceMs  = 0;
  m_poweredAtMs  = 0;
  m_wasPowered   = false;
  m_heldSinceMs = 0;
  m_heldFired   = false;
  m_probe       = PROBE_IDLE;
  m_limits      = ( safety_limits_t ){
    .currentA = 20.0f, .peakA = 30.0f, .peakMs = 500, .cells = 0, .cellMinV = 3.0f, .ntcMaxC = 80.0f };
  halFaultSetHandler( onFaultIsr );
}

static float clampf( float t_v, float t_lo, float t_hi ) { return t_v < t_lo ? t_lo : t_v > t_hi ? t_hi : t_v; }

void safetySetLimits( const safety_limits_t * t_limits ) {

  m_limits.currentA = clampf( t_limits->currentA, 1.0f, 24.0f );
  m_limits.peakA    = clampf( t_limits->peakA, m_limits.currentA, kSafetyPeakAMax );
  m_limits.peakMs   = t_limits->peakMs < kSafetyPeakMsMax ? t_limits->peakMs : kSafetyPeakMsMax;
  m_limits.cells    = t_limits->cells >= 3 && t_limits->cells <= 7 ? t_limits->cells : 0;
  m_limits.cellMinV = clampf( t_limits->cellMinV, 2.5f, 3.7f );
  m_limits.ntcMaxC  = clampf( t_limits->ntcMaxC, 40.0f, 120.0f );
  batterySetOcp( m_limits.peakA );
  batterySetPack( m_limits.cells, m_limits.cellMinV );
}

void safetyGetLimits( safety_limits_t * t_out ) { *t_out = m_limits; }

void safetyControlAlive( void ) {

  m_aliveMs   = halNowMs();
  m_aliveSeen = true;
}

// A hard cut for over-current, with one log line that says which limit it was (only for the cut that raises it).
static void overcurrent( const char * t_why ) {

  if ( !( m_faults & FAULT_BIT( FAULT_OVERCURRENT ) ) ) {

    logWrite( HAL_LOG_WARN, "%s", t_why );
  }
  raise( FAULT_OVERCURRENT );
}

static void overPeak( void ) {

  char why[48];
  snprintf( why, sizeof why, "Current above the peak limit of %.0f A", (double)m_limits.peakA );
  overcurrent( why );
}

// ---------------------------------------------------------------- fault line and load-switch probing

// Motor and brush are already cut; the first stage only waits to see whether that released the line.
static void startProbe( uint32_t t_now ) {

  raise( FAULT_POWER );  // until a rail is identified
  m_probe     = PROBE_OUTPUTS;
  m_probeAtMs = t_now;
}

// One probing stage per kSafetyProbeMs. Released after cutting motor and brush: the V_MOT switch was the source, the
// power fault stays. Otherwise each rail is switched off in turn; the one whose switch-off releases the line was the
// source and stays off.
static void stepProbe( uint32_t t_now, bool t_low ) {

  if ( PROBE_IDLE == m_probe || t_now - m_probeAtMs < kSafetyProbeMs ) {

    return;
  }
  if ( PROBE_OUTPUTS == m_probe ) {

    logWrite( HAL_LOG_INFO, t_low ? "Fault line still low with motor and brush off: probing the rails"
                                  : "Fault line released once motor and brush were off" );
    m_probe     = t_low ? PROBE_5V : PROBE_IDLE;
    m_probeAtMs = t_now;
    if ( t_low ) {

      railsBlock( RAIL_5V_EXT, true );
    }
    return;
  }
  hal_rail_t rail = PROBE_5V == m_probe ? RAIL_5V_EXT : RAIL_3V3_EXT;
  if ( !t_low ) {

    raise( PROBE_5V == m_probe ? FAULT_RAIL_5V : FAULT_RAIL_3V3 );
    clear( FAULT_POWER );
    m_probe = PROBE_IDLE;
    return;
  }
  railsBlock( rail, false );
  m_probeAtMs = t_now;
  m_probe     = PROBE_5V == m_probe ? PROBE_3V3 : PROBE_IDLE;
  if ( PROBE_3V3 == m_probe ) {

    railsBlock( RAIL_3V3_EXT, true );
  }
}

// One line per handled edge, so a log shows what pulled the line: its level at the interrupt (high there means a
// pulse shorter than the interrupt latency), at this step and after reading DIAG_ALRT (which releases a latched INA237
// alert), and the DIAG_ALRT flags.
static void logFaultLine( bool t_isr, bool t_isrLow, bool t_low, bool t_ina, uint16_t t_diag ) {

  const char * isr = !t_isr ? "none" : t_isrLow ? "low" : "high";
  const char * now = halFaultLineLow() ? "low" : "high";
  if ( t_ina ) {

    logWrite( HAL_LOG_WARN, "Fault line: interrupt %s, step %s, after DIAG %s; DIAG 0x%04X", isr,
              t_low ? "low" : "high", now, t_diag );
  }
  else {

    logWrite( HAL_LOG_WARN, "Fault line: interrupt %s, step %s, now %s; DIAG unread", isr, t_low ? "low" : "high",
              now );
  }
}

static void checkFaultLine( uint32_t t_now ) {

  bool isr    = m_isrFlag;
  bool isrLow = m_isrLow;
  bool low    = halFaultLineLow();
  bool edge   = isr || ( low && !m_lineLow );
  m_isrFlag   = false;
  m_lineLow   = low;
  if ( edge && PROBE_IDLE == m_probe ) {

    halOutputsKill();
    uint16_t diag = 0;
    bool     ina  = ERR_OK == batteryReadAlert( &diag );
    logFaultLine( isr, isrLow, low, ina, diag );
    if ( ina && ( diag & kInaDiagShuntOver ) ) {

      overPeak();
    }
    else if ( ina && ( diag & kInaDiagTempOver ) ) {

      raise( FAULT_OVERTEMP_BOARD );
    }
    else {

      startProbe( t_now );
    }
  }
  stepProbe( t_now, halFaultLineLow() );
}

// ---------------------------------------------------------------- supervised limits

// The averaged current: above the peak limit cuts at once (also covers an alert while the fault line was already
// low); above the current limit only once it lasted longer than peakMs, so a motor may draw more while it starts.
static void checkCurrent( uint32_t t_now, const battery_t * t_b ) {

  if ( !t_b->valid ) {

    return;  // a silent sensor is FAULT_NO_CURRENT_SENSE; the time above the limit keeps counting
  }
  if ( t_b->current > m_limits.peakA ) {

    overPeak();
  }
  else if ( t_b->current <= m_limits.currentA ) {

    m_overSinceMs = 0;
  }
  else if ( !m_overSinceMs ) {

    m_overSinceMs = t_now ? t_now : 1;
  }
  if ( m_overSinceMs && t_now - m_overSinceMs >= m_limits.peakMs ) {

    char why[64];
    snprintf( why, sizeof why, "Current above the limit of %.0f A for %lu ms", (double)m_limits.currentA,
              (unsigned long)( t_now - m_overSinceMs ) );
    overcurrent( why );
    m_overSinceMs = 0;
  }
}

// The motor must not run without current sense: silent for kSafetyNoSenseMs while powered (counted from the later of
// the last reading and the switch-on, so a start right after boot waits for the first reading).
static void checkSense( uint32_t t_now, const battery_t * t_b ) {

  bool powered = motorPowered();
  m_poweredAtMs = powered && !m_wasPowered ? t_now : m_poweredAtMs;
  m_wasPowered  = powered;
  uint32_t silent = t_b->ageMs < t_now - m_poweredAtMs ? t_b->ageMs : t_now - m_poweredAtMs;
  if ( t_b->valid ) {

    clear( FAULT_NO_CURRENT_SENSE );
  }
  else if ( powered && silent > kSafetyNoSenseMs ) {

    raise( FAULT_NO_CURRENT_SENSE );
  }
}

static void checkBattery( uint32_t t_now ) {

  battery_t b;
  batteryGet( &b );
  checkCurrent( t_now, &b );
  checkSense( t_now, &b );
  uint8_t cells = m_limits.cells ? m_limits.cells : b.cells;
  if ( !b.valid || !b.onBattery || !cells ) {

    m_underSinceMs = 0;
    return;
  }
  if ( b.voltage >= cells * m_limits.cellMinV ) {

    m_underSinceMs = 0;
  }
  else if ( !m_underSinceMs ) {

    m_underSinceMs = t_now ? t_now : 1;
  }
  else if ( t_now - m_underSinceMs >= kSafetyUnderMs ) {

    raise( FAULT_UNDERVOLTAGE );
  }
  if ( b.voltage >= cells * ( m_limits.cellMinV + 0.3f ) ) {

    clear( FAULT_UNDERVOLTAGE );
  }
}

// Raises above t_max, clears below t_max − 10 K, keeps the state in between.
static void hysteresis( safety_fault_t t_f, bool t_hot, bool t_cool ) {

  if ( t_hot ) {

    raise( t_f );
  }
  else if ( t_cool ) {

    clear( t_f );
  }
}

static void checkTemps( void ) {

  float     c, chip;
  battery_t b;
  if ( ntcTempC( &c ) ) {

    hysteresis( FAULT_OVERTEMP, c > m_limits.ntcMaxC, c < m_limits.ntcMaxC - 10.0f );
  }
  else if ( NTC_SHORT != ntcStatus() ) {

    clear( FAULT_OVERTEMP );  // probe removed (a hot NTC reads low, so "short" keeps the state)
  }
  batteryGet( &b );
  bool  chipOk = ntcChipC( &chip );
  float die    = b.valid ? b.dieC : -100.0f;
  chip         = chipOk ? chip : -100.0f;
  hysteresis( FAULT_OVERTEMP_BOARD, die > 100.0f || chip > 95.0f, die < 90.0f && chip < 85.0f );
}

// Milliseconds since the control loop last reported. The stamp can be newer than t_now: safetyStep takes its time
// before a blocking I2C read during which the control task runs, and the watchdog timer runs on the other core. Such a
// stamp means no idle time (unsigned, the difference would wrap to about 49 days and raise a false stall).
static uint32_t controlIdleMs( uint32_t t_now ) {

  int32_t idle = (int32_t)( t_now - m_aliveMs );
  return idle > 0 ? (uint32_t)idle : 0;
}

static void checkStall( uint32_t t_now ) {

  if ( m_aliveSeen && controlIdleMs( t_now ) > kSafetyStallMs ) {

    raise( FAULT_STALL );
  }
}

// TRIG, PLUS and MINUS held together for 1 s: stop latch (once per hold).
static void checkButtons( uint32_t t_now ) {

  bool all = buttonDown( BTN_TRIG ) && buttonDown( BTN_PLUS ) && buttonDown( BTN_MINUS );
  if ( !all ) {

    m_heldSinceMs = 0;
    m_heldFired   = false;
    return;
  }
  if ( !m_heldSinceMs ) {

    m_heldSinceMs = t_now ? t_now : 1;
  }
  if ( !m_heldFired && t_now - m_heldSinceMs >= kSafetyStopHoldMs ) {

    m_heldFired = true;
    safetyStop();
  }
}

void safetyStep( void ) {

  uint32_t now = halNowMs();
  checkFaultLine( now );
  checkBattery( now );
  checkTemps();
  checkStall( now );
  checkButtons( now );
}

void safetyWatchdog( void ) {

  uint32_t idle = controlIdleMs( halNowMs() );
  if ( !m_aliveSeen || idle <= kSafetyStallMs ) {

    return;
  }
  halOutputsKill();
  raise( FAULT_STALL );
  if ( idle > kSafetyStallResetMs ) {

    halReset( HAL_RESET_NORMAL );
  }
}

// ---------------------------------------------------------------- session rules

void safetyStop( void ) {

  setArmed( false );  // STOP ends the arm: after safety.reset a person arms again
  if ( !m_stopped ) {

    m_stopped = true;
    eventsPost( EVT_SAFETY, "stop", NULL, 1, 0 );
    logWrite( HAL_LOG_WARN, "Stop latch set" );
  }
}

err_t safetyReset( void ) {

  setArmed( false );  // after a reset a person arms again, also if an arm raced the STOP
  m_stopped = false;
  for ( int f = 0; f < FAULT_COUNT; ++f ) {

    if ( FAULT_BIT( f ) & kHardFaults ) {

      clear( (safety_fault_t)f );
    }
  }
  railsBlock( RAIL_3V3_EXT, false );
  railsBlock( RAIL_5V_EXT, false );
  m_probe   = PROBE_IDLE;
  m_lineLow = false;  // a line still held low counts as a new fault at the next step
  eventsPost( EVT_SAFETY, "reset", NULL, 0, 0 );
  return ERR_OK;
}

bool safetyStopped( void ) { return m_stopped; }

void safetyBootDone( void ) {

  bool before   = safetyInhibited();
  m_bootInhibit = false;
  postInhibit( before );
}

void safetySetPreview( bool t_preview ) {

  bool before  = safetyInhibited();
  m_preview    = t_preview;
  m_armed      = t_preview && m_armed;
  m_unattended = t_preview && m_unattended;
  postInhibit( before );
}

bool safetyPreview( void ) { return m_preview; }

void safetySetMenu( bool t_open ) {

  bool before = safetyInhibited();
  m_menu      = t_open;
  postInhibit( before );
}

bool safetyMenu( void ) { return m_menu; }

// An unattended preview stays disarmed until a controlling session is back (configsSessionBack), and nothing arms
// while STOP or a fault is latched. The link task arms while the safety task may stop: safetyReset disarms as well,
// so an arm that slips in beside a STOP never outlives the reset.
void safetyArm( bool t_armed ) { setArmed( t_armed && !safetyBlocked() && !( m_preview && m_unattended ) ); }

bool safetyArmed( void ) { return m_armed; }

void safetySetLinked( bool t_linked ) { m_linked = t_linked; }

void safetySetUnattended( bool t_on ) {

  m_unattended = t_on;
  if ( t_on ) {

    setArmed( false );
  }
}

bool safetyLinked( void ) { return m_linked; }

void safetySetShutdown( bool t_on ) { m_shutdown = t_on; }

// ---------------------------------------------------------------- queries

bool safetyInhibited( void ) { return m_bootInhibit || ( m_preview && !m_armed ) || m_menu; }

bool safetyBlocked( void ) { return m_faults || m_stopped || m_isrFlag || ( halFaultLineLow() && !m_lineLow ); }

bool safetyOutputsAllowed( void ) { return !safetyBlocked() && !safetyInhibited(); }

bool safetyActuatorsHeld( void ) {

  return !safetyOutputsAllowed() || ( m_preview && ( !m_linked || m_unattended ) ) || m_shutdown;
}

bool safetyHardCut( void ) { return 0 != ( m_faults & kHardFaults ); }

uint32_t safetyFaults( void ) { return m_faults; }

const char * safetyFaultName( safety_fault_t t_fault ) { return t_fault < FAULT_COUNT ? kFaultNames[t_fault] : "?"; }

const char * safetyStateName( void ) {

  return m_faults ? "fault" : m_stopped ? "stopped" : safetyInhibited() ? "inhibited" : "ok";
}
