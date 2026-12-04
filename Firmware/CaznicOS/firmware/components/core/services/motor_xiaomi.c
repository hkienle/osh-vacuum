// motor_xiaomi.c – Motor protocol `xiaomi` (experimental, PLAN §3.10): a Xiaomi G-series ESC over UART 9600 8E1 on
// J61 (TX IO17; RX IO18 is inverted by the NPN stage, which the HAL undoes).
//
// The frames are the ones of the V2 test suite (Firmware/osh-v2-test-firmware motsig.c, from Firmware/v1):
// - a wake byte 0xFE before the first frame;
// - while running, CTRL and SETP alternate: SETP 25 ms after CTRL, CTRL 50 ms after SETP;
//     CTRL  AC 03 07 <mode> 55 <run ? 02 : 00> 00 02 00 00 00 <sum>
//     SETP  AC 01 03 <run ? mode : 00> <speed hi> <speed lo> 00 <sum>
//   sum = byte sum of everything between the AC header and the sum byte;
// - the ESC knows three modes with fixed speeds: eco (1, 150), mid (2, 300), boost (3, 550). The motor level (0–100 %)
//   picks one with the node's eco_below and boost_above; any level above 0 runs at least eco;
// - stopping sends CTRL and SETP with the run bits off three times, 75 ms apart (the mode byte is then 1, as the test
//   suite sent it).
// Risk R3 in the plan: these frames did not run a motor on V2 yet, so the protocol stays an expert option until a
// capture of an original controller confirms them. Nothing is read back (no rpm from the ESC).
#include <string.h>

#include "hal/hal.h"
#include "services/motor_proto.h"

enum {
  kXgBaud      = 9600,
  kXgWake      = 0xFE,
  kXgCtrlLen   = 12,
  kXgSetpLen   = 8,
  kXgSetpMs    = 25,  // CTRL → SETP
  kXgCtrlMs    = 50,  // SETP → CTRL
  kXgStopMs    = 75,  // between the stop frame pairs
  kXgStopPairs = 3,
};

typedef enum { XG_OFF = 0, XG_ECO = 1, XG_MID = 2, XG_BOOST = 3 } xg_mode_t;

static const uint16_t kXgSpeed[] = { 0, 150, 300, 550 };  // per xg_mode_t

static const motor_cfg_t * m_cfg;
static xg_mode_t           m_mode;    // requested mode, XG_OFF while idle
static bool                m_woke;    // the wake byte went out
static bool                m_setpNext;
static uint8_t             m_stops;   // stop frame pairs still to send
static uint32_t            m_lastMs;  // time of the last frame (or the wake byte)

// ---------------------------------------------------------------- frames

static uint8_t frameSum( const uint8_t * t_f, size_t t_n ) {

  uint8_t sum = 0;
  for ( size_t k = 1; k + 1 < t_n; ++k ) {

    sum = (uint8_t)( sum + t_f[k] );
  }
  return sum;
}

static void send( uint8_t * t_f, size_t t_n ) {

  t_f[t_n - 1] = frameSum( t_f, t_n );
  halMotorUartWrite( t_f, t_n );
}

static void sendCtrl( bool t_run ) {

  uint8_t mode            = t_run ? (uint8_t)m_mode : (uint8_t)XG_ECO;
  uint8_t f[kXgCtrlLen]   = { 0xAC, 0x03, 0x07, mode, 0x55, (uint8_t)( t_run ? 2 : 0 ), 0, 2, 0, 0, 0, 0 };
  send( f, sizeof f );
}

static void sendSetp( bool t_run ) {

  uint16_t speed          = t_run ? kXgSpeed[m_mode] : 0;
  uint8_t  f[kXgSetpLen]  = { 0xAC, 0x01, 0x03, (uint8_t)( t_run ? m_mode : 0 ), (uint8_t)( speed >> 8 ), (uint8_t)speed, 0, 0 };
  send( f, sizeof f );
}

// ---------------------------------------------------------------- protocol

static xg_mode_t modeFor( float t_level ) {

  if ( t_level <= 0 ) {

    return XG_OFF;
  }
  if ( t_level < m_cfg->ecoBelow ) {

    return XG_ECO;
  }
  return t_level > m_cfg->boostAbove ? XG_BOOST : XG_MID;
}

static void xiaomiSet( float t_level ) {

  xg_mode_t mode = modeFor( t_level );
  if ( XG_OFF != mode && !m_woke ) {

    uint8_t wake = kXgWake;
    halMotorUartWrite( &wake, 1 );
    m_woke     = true;
    m_setpNext = false;
    m_lastMs   = halNowMs();
  }
  if ( XG_OFF == mode && XG_OFF != m_mode ) {

    m_stops = kXgStopPairs;
  }
  else if ( XG_OFF != mode ) {

    m_stops = 0;  // running again before the stop frames were out
  }
  m_mode = mode;
}

static void xiaomiIdle( void ) { xiaomiSet( 0 ); }

static bool xiaomiStart( const motor_cfg_t * t_cfg ) {

  m_cfg      = t_cfg;
  m_mode     = XG_OFF;
  m_woke     = false;
  m_setpNext = false;
  m_stops    = 0;
  halMotorSigMode( MOTSIG_UART );
  halMotorUartConfig( kXgBaud, 'E' );
  return true;
}

// Frame timing; called every control tick by the motor service.
static void xiaomiStep( uint32_t t_nowMs ) {

  uint32_t since = t_nowMs - m_lastMs;
  if ( m_stops ) {

    if ( since >= kXgStopMs ) {

      sendCtrl( false );
      sendSetp( false );
      m_stops--;
      m_lastMs = t_nowMs;
    }
    return;
  }
  if ( XG_OFF == m_mode ) {

    return;
  }
  if ( since >= ( m_setpNext ? kXgSetpMs : kXgCtrlMs ) ) {

    if ( m_setpNext ) {

      sendSetp( true );
    }
    else {

      sendCtrl( true );
    }
    m_setpNext = !m_setpNext;
    m_lastMs   = t_nowMs;
  }
}

// A hard cut skips the idle phase: one stop pair goes out (MOT_EN is dropping anyway), then the pin is released.
static void xiaomiStop( void ) {

  if ( m_woke ) {

    sendCtrl( false );
    sendSetp( false );
  }
  m_mode = XG_OFF;
  halMotorSigMode( MOTSIG_OFF );
}

const motor_proto_t g_motorXiaomi = {
  .id        = "xiaomi",
  .available = true,
  .start     = xiaomiStart,
  .set       = xiaomiSet,
  .idle      = xiaomiIdle,
  .stop      = xiaomiStop,
  .step      = xiaomiStep,
  .armMs     = 1000,  // the ESC boots from V_MOT; the test suite always had V_MOT on long before the wake byte
};
