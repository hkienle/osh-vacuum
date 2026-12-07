// motor.c – Motor sequencing. Rules (PLAN §3.8c): MOT_EN goes high only from OFF after the minimum off time; a run
// request during STOPPING returns to RUNNING without touching MOT_EN; MOT_EN goes low only when the tacho reads
// < 50 rpm for 300 ms or after the coast-down timeout; a hard cut switches off at once (FAULT). A run request seen
// while safety blocks the outputs (fault, stop latch) or inhibits them (boot, unarmed preview, device menu) must be
// released once before the motor starts: lifting a block never starts it by itself (Apply, arming, closing the menu).
#include "services/motor.h"

#include <string.h>

#include "base/events.h"
#include "hal/hal.h"
#include "services/rails.h"
#include "services/safety.h"

enum { kTachoSamples = kMotorRpmWindowMs / 10 + 1 };

static const motor_proto_t * const kProtos[] = { &g_motorPwm, &g_motorServo, &g_motorXiaomi };

static motor_cfg_t           m_cfg;            // in use; live parameters change it in place
static motor_cfg_t           m_next;           // protocol or logic level change waiting for OFF
static bool                  m_switchPending;
static const motor_proto_t * m_proto;          // running protocol between STARTING and OFF
static bool                  m_owned;
static bool                  m_run;
static float                 m_target;
static bool                  m_hold5v;
static motor_state_t         m_state;
static uint32_t              m_stateAtMs;
static uint32_t              m_offAtMs;
static uint32_t              m_lastStepMs;
static float                 m_level;
static bool                  m_powered;
static bool                  m_needRelease;
static uint32_t              m_tachoCount[kTachoSamples];
static uint32_t              m_tachoMs[kTachoSamples];
static uint8_t               m_tachoHead;
static bool                  m_tachoRun;   // the tacho showed pulses during this run
static bool                  m_tachoEver;  // … since the motor was claimed
static float                 m_rpm;
static uint32_t              m_lowSinceMs;

static const char * const kStateNames[MOTOR_STATE_COUNT] = { "off", "starting", "running", "stopping", "fault" };

const motor_proto_t * motorProtoFind( const char * t_id ) {

  for ( size_t k = 0; k < sizeof kProtos / sizeof kProtos[0]; ++k ) {

    if ( 0 == strcmp( kProtos[k]->id, t_id ) ) {

      return kProtos[k];
    }
  }
  return NULL;
}

static void setState( motor_state_t t_state, uint32_t t_now ) {

  m_state     = t_state;
  m_stateAtMs = t_now;
  eventsPost( EVT_MOTOR, kStateNames[t_state], NULL, 0, 0 );
}

void motorInit( void ) {

  memset( &m_cfg, 0, sizeof m_cfg );
  m_switchPending = false;
  m_proto         = NULL;
  m_owned         = false;
  m_run           = false;
  m_target        = 0;
  m_hold5v        = false;
  m_state         = MOTOR_OFF;
  m_offAtMs       = halNowMs() - kMotorMinOffMs;
  m_lastStepMs    = halNowMs();
  m_level         = 0;
  m_powered       = false;
  m_needRelease   = false;
  m_tachoHead     = 0;
  m_tachoRun      = false;
  m_tachoEver     = false;
  m_rpm           = 0;
  m_lowSinceMs    = 0;
  for ( int k = 0; k < kTachoSamples; ++k ) {

    m_tachoCount[k] = halTachoCount();
    m_tachoMs[k]    = m_lastStepMs;
  }
  halMotorEnable( false );
  halMotorSigMode( MOTSIG_OFF );
}

static void hold5v( bool t_hold ) {

  if ( t_hold != m_hold5v ) {

    m_hold5v = t_hold;
    t_hold ? railsHold( RAIL_5V_EXT ) : railsRelease( RAIL_5V_EXT );
  }
}

err_t motorClaim( const motor_cfg_t * t_cfg ) {

  const motor_proto_t * p = motorProtoFind( t_cfg->protocol );
  if ( m_owned ) {

    return ERR_BUSY;
  }
  if ( !p || !p->available ) {

    return ERR_UNSUPPORTED;
  }
  m_owned     = true;
  m_run       = false;
  m_tachoEver = false;
  motorConfigure( t_cfg );
  return ERR_OK;
}

void motorConfigure( const motor_cfg_t * t_cfg ) {

  bool structural = 0 != strcmp( t_cfg->protocol, m_cfg.protocol ) || t_cfg->logic5v != m_cfg.logic5v;
  if ( structural && MOTOR_OFF != m_state ) {

    m_next          = *t_cfg;
    m_switchPending = true;  // stop with the old protocol first
    return;
  }
  m_cfg = *t_cfg;
  hold5v( m_owned && m_cfg.logic5v );
}

void motorRelease( void ) {

  m_owned = false;
  m_run   = false;
  hold5v( false );
}

void motorRequest( bool t_run, float t_levelPct ) {

  m_run    = t_run;
  m_target = t_levelPct < 0 ? 0 : t_levelPct > 100 ? 100 : t_levelPct;
}

// ---------------------------------------------------------------- tacho

static void updateTacho( uint32_t t_now ) {

  uint32_t count  = halTachoCount();
  uint8_t  oldest = (uint8_t)( ( m_tachoHead + 1 ) % kTachoSamples );
  if ( count != m_tachoCount[m_tachoHead] ) {

    m_tachoRun  = m_tachoRun || m_powered;
    m_tachoEver = true;
  }
  m_tachoHead               = oldest;
  m_tachoCount[m_tachoHead] = count;
  m_tachoMs[m_tachoHead]    = t_now;
  uint8_t  from             = (uint8_t)( ( m_tachoHead + 1 ) % kTachoSamples );
  uint32_t span             = t_now - m_tachoMs[from];
  m_rpm = m_cfg.tachoPpr && span ? (float)( count - m_tachoCount[from] ) * 60000.0f / ( (float)m_cfg.tachoPpr * span ) : 0;
}

static bool rpmValid( void ) { return m_cfg.tachoPpr > 0 && m_tachoEver; }

// ---------------------------------------------------------------- transitions

static void startMotor( uint32_t t_now ) {

  m_proto = motorProtoFind( m_cfg.protocol );
  if ( !m_proto || !m_proto->available ) {

    m_proto = NULL;
    return;
  }
  halMotorEnable( true );
  m_powered  = true;
  m_tachoRun = false;
  m_level    = 0;
  m_proto->start( &m_cfg );
  setState( MOTOR_STARTING, t_now );
}

static void beginStop( uint32_t t_now ) {

  m_proto->idle();
  m_level      = 0;
  m_lowSinceMs = 0;
  setState( MOTOR_STOPPING, t_now );
}

static void switchOff( uint32_t t_now, motor_state_t t_state ) {

  halMotorEnable( false );
  if ( m_proto ) {

    m_proto->stop();
  }
  m_proto   = NULL;
  m_powered = false;
  m_level   = 0;
  m_offAtMs = t_now;
  setState( t_state, t_now );
}

static void applyPendingSwitch( void ) {

  if ( m_switchPending ) {

    m_switchPending = false;
    m_cfg           = m_next;
    hold5v( m_owned && m_cfg.logic5v );
  }
}

// True when the coast-down is over: tacho below kMotorStopRpm for kMotorStopHoldMs, or the timeout.
static bool coastDone( uint32_t t_now ) {

  if ( m_tachoRun && rpmValid() ) {

    if ( m_rpm >= kMotorStopRpm ) {

      m_lowSinceMs = 0;
    }
    else if ( !m_lowSinceMs ) {

      m_lowSinceMs = t_now ? t_now : 1;
    }
    else if ( t_now - m_lowSinceMs >= kMotorStopHoldMs ) {

      return true;
    }
  }
  return t_now - m_stateAtMs >= ( m_tachoRun ? kMotorCoastTachoMs : kMotorCoastNoTachoMs );
}

static void slew( uint32_t t_dtMs ) {

  float s    = m_target > m_level ? m_cfg.rampUpS : m_cfg.rampDownS;
  float step = s > 0 ? 100.0f * (float)t_dtMs / ( s * 1000.0f ) : 100.0f;
  float diff = m_target - m_level;
  m_level += diff > step ? step : diff < -step ? -step : diff;
}

// ---------------------------------------------------------------- step

static void stepStarting( uint32_t t_now, bool t_go ) {

  if ( !t_go ) {

    beginStop( t_now );
  }
  else if ( t_now - m_stateAtMs >= kMotorSoftStartMs + m_proto->armMs ) {

    setState( MOTOR_RUNNING, t_now );
  }
}

static void stepRunning( uint32_t t_now, uint32_t t_dt, bool t_go ) {

  if ( !t_go ) {

    beginStop( t_now );
    return;
  }
  if ( m_proto->noRamp ) {

    m_level = m_target;
  }
  else {

    slew( t_dt );
  }
  m_proto->set( m_level );
}

static void stepState( uint32_t t_now, uint32_t t_dt, bool t_go ) {

  switch ( m_state ) {

    case MOTOR_OFF:
      applyPendingSwitch();
      if ( t_go && t_now - m_offAtMs >= kMotorMinOffMs ) {

        startMotor( t_now );
      }
      break;
    case MOTOR_STARTING: stepStarting( t_now, t_go ); break;
    case MOTOR_RUNNING: stepRunning( t_now, t_dt, t_go ); break;
    case MOTOR_STOPPING:
      if ( t_go ) {

        setState( MOTOR_RUNNING, t_now );  // MOT_EN never toggles here
      }
      else if ( coastDone( t_now ) ) {

        switchOff( t_now, MOTOR_OFF );
      }
      break;
    case MOTOR_FAULT:
      if ( !safetyHardCut() ) {

        setState( MOTOR_OFF, t_now );
      }
      break;
    default: break;
  }
}

void motorStep( void ) {

  uint32_t now = halNowMs();
  uint32_t dt  = now - m_lastStepMs > 100 ? 100 : now - m_lastStepMs;
  m_lastStepMs = now;
  updateTacho( now );
  if ( m_proto && m_proto->step ) {

    m_proto->step( now );
  }
  bool want = m_owned && m_run && !m_switchPending;
  if ( !want ) {

    m_needRelease = false;
  }
  else if ( safetyBlocked() || safetyInhibited() ) {

    m_needRelease = true;  // no automatic start when a fault, the stop latch or an inhibit ends
  }
  if ( safetyHardCut() && MOTOR_OFF != m_state && MOTOR_FAULT != m_state ) {

    switchOff( now, MOTOR_FAULT );
    return;
  }
  stepState( now, dt, want && safetyOutputsAllowed() && !m_needRelease );
}

void motorGetStatus( motor_status_t * t_out ) {

  motor_telemetry_t esc = { 0 };
  bool              tel = m_proto && m_proto->telemetry && m_proto->telemetry( &esc ) && esc.rpmValid;
  t_out->state          = m_state;
  t_out->level          = m_level;
  t_out->rpm            = tel ? esc.rpm : m_rpm;
  t_out->rpmValid       = tel || rpmValid();
  t_out->powered        = m_powered;
}

motor_state_t motorState( void ) { return m_state; }

bool motorPowered( void ) { return m_powered; }

const char * motorStateName( motor_state_t t_state ) { return t_state < MOTOR_STATE_COUNT ? kStateNames[t_state] : "?"; }
