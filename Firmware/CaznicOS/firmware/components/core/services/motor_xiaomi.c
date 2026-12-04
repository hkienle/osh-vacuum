// motor_xiaomi.c – Motor protocol `xiaomi` (experimental, PLAN §3.10): a Xiaomi G-series ESC over UART 9600 8E1 on
// J61 (TX IO17; RX IO18 is inverted by the NPN stage, which the HAL undoes).
//
// Reference: the V1 firmware, which ran the ESC (Firmware/v1/src/motor_xiaomi_g). Frames, sequence and the gaps on the
// wire follow it. The V2 test suite (osh-v2-test-firmware motsig.c) sent the same running frames with other timing and
// did not run a motor on V2; the prime suspect there is the board (R606, 10 kΩ in series with TX, PLAN §3.10).
// What V1 did not exercise: it switched the ESC's supply on and off together with the frames, so its wake byte went to
// an ESC that was just powering up, and its stop frames to one that was losing power. Here the ESC is powered before
// the wake byte and stays powered through the stop sequence and the coast-down; the bench has to confirm both.
// - The ESC is switched on with MOT_EN; after the soft start a wake byte 0xFE goes out, the first CTRL 30 ms later.
// - While running, CTRL and SETP alternate, SETP at least 40 ms after CTRL and CTRL at least 60 ms after SETP (a
//   100 ms cycle). V1 waited for each frame to leave the wire before it timed the next one, so these are its gaps on
//   the wire (25 ms + a 13.75 ms CTRL, 50 ms + a 9.2 ms SETP), measured from frame start to frame start:
//     CTRL  AC 03 07 <mode> 55 <run ? 02 : 00> 00 02 00 00 00 <sum>
//     SETP  AC 01 03 <run ? mode : 00> <speed hi> <speed lo> 00 <sum>
//   sum = byte sum of everything between the AC header and the sum byte; a frame is len + 5 bytes (byte 2 = len).
// - Three modes with fixed speeds: eco (1, 150), mid (2, 300), boost (3, 550). The motor level (0–100 %) picks one
//   with the node's eco_below and boost_above; any level above 0 runs at least eco. No ramp: the mode changes at once.
// - Stopping: CTRL with the run bit off at once (its mode byte repeats the last running mode), SETP stop 30 ms later,
//   and that pair twice more, each CTRL 75 ms after the SETP before it. Done 250 ms after the release.
// - Gaps are minimums on the 10 ms control tick: a late tick delays the next frame, it never pulls one closer.
// - Replies are counted, not interpreted: the device log says how many bytes and well-formed frames came back (and how
//   many were copies of our own frames, i.e. TX reaching RX), and shows the first frame, which tells on the bench
//   whether the ESC understands us. Nothing is read back for control (no rpm from the ESC).
#include <stdio.h>
#include <string.h>

#include "base/log.h"
#include "hal/hal.h"
#include "services/motor_proto.h"

enum {
  kXgBaud       = 9600,
  kXgWake       = 0xFE,
  kXgHeader     = 0xAC,
  kXgCtrlLen    = 12,
  kXgSetpLen    = 8,
  kXgWakeMs     = 30,    // wake byte → first CTRL (V1: 26 ms on the wire)
  kXgSetpMs     = 40,    // CTRL → SETP while running (V1: 39 ms)
  kXgCtrlMs     = 60,    // SETP → CTRL while running (V1: 59 ms)
  kXgStopSetpMs = 30,    // CTRL stop → SETP stop (V1: 39 ms in the first round, 25 ms in the others)
  kXgStopMs     = 75,    // SETP stop → next CTRL stop (V1: 75 ms)
  kXgStopPairs  = 3,
  kXgRxFrameMax = 40,    // longest reply frame counted
  kXgRxGapMs    = 60,    // a reply frame unfinished for this long is dropped (40 bytes take 46 ms)
  kXgRxLogMs    = 5000,  // reply counts go to the log at most this often while they change
  kXgRxShowMax  = 20,    // bytes of the first reply frame shown in the log
};

typedef enum { XG_OFF = 0, XG_ECO = 1, XG_MID = 2, XG_BOOST = 3 } xg_mode_t;
typedef enum { STOP_NONE = 0, STOP_WAIT_SETP, STOP_WAIT_CTRL } xg_stop_t;

static const uint16_t kXgSpeed[] = { 0, 150, 300, 550 };  // per xg_mode_t

static const motor_cfg_t * m_cfg;
static xg_mode_t           m_mode;       // requested mode, XG_OFF while idle
static xg_mode_t           m_lastRun;    // the last running mode; the stop CTRL repeats it
static bool                m_woke;       // the wake byte went out since the ESC was switched on
static bool                m_setpNext;
static xg_stop_t           m_stop;       // where the stop sequence is
static uint8_t             m_stopSetps;  // SETP stop frames sent
static uint32_t            m_lastMs;     // when the previous frame went out (or the point the next gap counts from)
// The frames sent last, to recognise them coming back on RX: two CTRL, because a stop or resume sends the next CTRL
// before the echo of the one before it is read; a SETP is always at least 30 ms apart from the next.
static uint8_t             m_sentCtrl[2][kXgCtrlLen];
static uint8_t             m_sentSetp[kXgSetpLen];

// replies
static uint8_t  m_rx[kXgRxFrameMax];  // the frame being received, starting with its header
static size_t   m_rxLen;
static uint32_t m_rxLastMs;           // when the last byte arrived
static uint32_t m_rxBytes;
static uint32_t m_rxFrames;           // well-formed frames that are not ours
static uint32_t m_rxEchoes;           // well-formed frames identical to one we sent
static uint32_t m_rxLogged;           // m_rxBytes at the last log line
static uint32_t m_rxLogMs;

// ---------------------------------------------------------------- frames

static uint8_t frameSum( const uint8_t * t_f, size_t t_n ) {

  uint8_t sum = 0;
  for ( size_t k = 1; k + 1 < t_n; ++k ) {

    sum = (uint8_t)( sum + t_f[k] );
  }
  return sum;
}

static void send( uint8_t * t_f, size_t t_n, uint8_t * t_copy ) {

  t_f[t_n - 1] = frameSum( t_f, t_n );
  memcpy( t_copy, t_f, t_n );
  halMotorUartWrite( t_f, t_n );
}

static void sendCtrl( bool t_run ) {

  uint8_t mode          = (uint8_t)( t_run ? m_mode : m_lastRun );
  uint8_t f[kXgCtrlLen] = { kXgHeader, 0x03, 0x07, mode, 0x55, (uint8_t)( t_run ? 2 : 0 ), 0, 2, 0, 0, 0, 0 };
  memcpy( m_sentCtrl[1], m_sentCtrl[0], kXgCtrlLen );
  send( f, sizeof f, m_sentCtrl[0] );
}

static void sendSetp( bool t_run ) {

  uint16_t speed         = t_run ? kXgSpeed[m_mode] : 0;
  uint8_t  f[kXgSetpLen] = { kXgHeader, 0x01, 0x03, (uint8_t)( t_run ? m_mode : 0 ), (uint8_t)( speed >> 8 ), (uint8_t)speed,
                             0, 0 };
  send( f, sizeof f, m_sentSetp );
}

// True when at least t_gapMs passed since the previous frame; then the next gap counts from t_now. Gaps are minimums,
// as in V1: a late control tick delays the following frames instead of sending two closer together.
static bool due( uint32_t t_now, uint32_t t_gapMs ) {

  if ( t_now - m_lastMs < t_gapMs ) {

    return false;
  }
  m_lastMs = t_now;
  return true;
}

// ---------------------------------------------------------------- replies

// Drops the first t_n bytes of the frame being received and whatever follows them up to the next header.
static void rxDrop( size_t t_n ) {

  size_t k = t_n;
  while ( k < m_rxLen && kXgHeader != m_rx[k] ) {

    ++k;
  }
  memmove( m_rx, m_rx + k, m_rxLen - k );
  m_rxLen -= k;
}

static void rxFrame( size_t t_n ) {

  bool echo = ( kXgCtrlLen == t_n && ( 0 == memcmp( m_rx, m_sentCtrl[0], t_n ) || 0 == memcmp( m_rx, m_sentCtrl[1], t_n ) ) ) ||
              ( kXgSetpLen == t_n && 0 == memcmp( m_rx, m_sentSetp, t_n ) );
  if ( echo ) {

    ++m_rxEchoes;
    return;
  }
  if ( 0 == m_rxFrames++ ) {

    char   hex[3 * kXgRxShowMax + 1] = "";
    size_t show                      = t_n < kXgRxShowMax ? t_n : kXgRxShowMax;
    for ( size_t k = 0; k < show; ++k ) {

      snprintf( hex + 3 * k, sizeof hex - 3 * k, " %02X", m_rx[k] );
    }
    logWrite( HAL_LOG_INFO, "Xiaomi ESC first reply:%s%s", hex, show < t_n ? " ..." : "" );
  }
}

// Takes one received byte. A frame counts when its length byte and its sum fit (AC, type, len, len + 1 bytes, sum); a
// candidate that cannot be one is given up from its next header on, so noise before a frame does not swallow it.
static void rxByte( uint8_t t_byte ) {

  if ( 0 == m_rxLen && kXgHeader != t_byte ) {

    return;
  }
  m_rx[m_rxLen++] = t_byte;
  while ( m_rxLen >= 3 ) {

    size_t want = (size_t)m_rx[2] + 5;
    if ( want > sizeof m_rx ) {

      rxDrop( 1 );  // not a frame of this shape
    }
    else if ( m_rxLen < want ) {

      return;
    }
    else if ( m_rx[want - 1] == frameSum( m_rx, want ) ) {

      rxFrame( want );
      rxDrop( want );
    }
    else {

      rxDrop( 1 );
    }
  }
}

// Counts what the ESC sends back. Before the wake byte (V_MOT coming up) everything is dropped.
static void readReplies( uint32_t t_now, bool t_discard ) {

  uint8_t buf[64];
  size_t  n;
  if ( m_rxLen && t_now - m_rxLastMs > kXgRxGapMs ) {

    m_rxLen = 0;  // the rest of that frame never came
  }
  while ( ( n = halMotorUartRead( buf, sizeof buf ) ) > 0 ) {

    if ( t_discard ) {

      continue;
    }
    m_rxBytes += (uint32_t)n;
    m_rxLastMs = t_now;
    for ( size_t k = 0; k < n; ++k ) {

      rxByte( buf[k] );
    }
  }
  if ( t_discard ) {

    m_rxLen = 0;
  }
}

static void logReplies( uint32_t t_now, bool t_final ) {

  if ( m_rxBytes == m_rxLogged || ( !t_final && t_now - m_rxLogMs < kXgRxLogMs ) ) {

    return;
  }
  logWrite( HAL_LOG_INFO, "Xiaomi ESC replied: %lu bytes, %lu frames; own frames echoed: %lu",
            (unsigned long)m_rxBytes, (unsigned long)m_rxFrames, (unsigned long)m_rxEchoes );
  m_rxLogged = m_rxBytes;
  m_rxLogMs  = t_now;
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
  uint32_t  now  = halNowMs();
  if ( XG_OFF != mode ) {

    if ( !m_woke ) {

      readReplies( now, true );  // whatever RX saw while V_MOT came up
      uint8_t wake = kXgWake;
      halMotorUartWrite( &wake, 1 );
      m_woke     = true;
      m_setpNext = false;
      m_lastMs   = now - ( kXgCtrlMs - kXgWakeMs );  // the first CTRL kXgWakeMs after the wake byte
    }
    else if ( XG_OFF == m_mode ) {

      m_setpNext = false;  // running again, also in the middle of the stop sequence: CTRL at the next step
      m_lastMs   = now - kXgCtrlMs;
    }
    m_stop    = STOP_NONE;
    m_lastRun = mode;
  }
  else if ( XG_OFF != m_mode && m_woke ) {

    sendCtrl( false );  // the stop starts at once
    m_stop      = STOP_WAIT_SETP;
    m_stopSetps = 0;
    m_lastMs    = now;
  }
  m_mode = mode;
}

static void xiaomiIdle( void ) { xiaomiSet( 0 ); }

static bool xiaomiStart( const motor_cfg_t * t_cfg ) {

  m_cfg       = t_cfg;
  m_mode      = XG_OFF;
  m_lastRun   = XG_ECO;
  m_woke      = false;
  m_setpNext  = false;
  m_stop      = STOP_NONE;
  m_stopSetps = 0;
  memset( m_sentCtrl, 0, sizeof m_sentCtrl );
  memset( m_sentSetp, 0, sizeof m_sentSetp );
  m_rxLen    = 0;
  m_rxBytes  = 0;
  m_rxFrames = 0;
  m_rxEchoes = 0;
  m_rxLogged = 0;
  m_rxLogMs  = halNowMs() - kXgRxLogMs;  // the first replies are logged at once
  halMotorSigMode( MOTSIG_UART );
  halMotorUartConfig( kXgBaud, 'E' );
  return true;
}

// Frame timing; called every control tick by the motor service.
static void xiaomiStep( uint32_t t_nowMs ) {

  readReplies( t_nowMs, !m_woke );
  logReplies( t_nowMs, false );
  if ( STOP_WAIT_SETP == m_stop ) {

    if ( due( t_nowMs, kXgStopSetpMs ) ) {

      sendSetp( false );
      m_stop = ++m_stopSetps >= kXgStopPairs ? STOP_NONE : STOP_WAIT_CTRL;
    }
    return;
  }
  if ( STOP_WAIT_CTRL == m_stop ) {

    if ( due( t_nowMs, kXgStopMs ) ) {

      sendCtrl( false );
      m_stop = STOP_WAIT_SETP;
    }
    return;
  }
  if ( XG_OFF == m_mode ) {

    return;
  }
  if ( due( t_nowMs, m_setpNext ? kXgSetpMs : kXgCtrlMs ) ) {

    if ( m_setpNext ) {

      sendSetp( true );
    }
    else {

      sendCtrl( true );
    }
    m_setpNext = !m_setpNext;
  }
}

// Called after MOT_EN went low (motor.c switchOff): V_MOT is off, so nothing written now would reach the ESC, and the
// UART is released at once. The stop sequence ended long before (a coast-down takes at least 300 ms).
static void xiaomiStop( void ) {

  logReplies( halNowMs(), true );
  m_mode = XG_OFF;
  m_stop = STOP_NONE;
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
  .armMs     = 0,     // frames start when the soft start is over (V1 sent them as soon as the ESC had power)
  .noRamp    = true,  // three fixed modes: the level jumps, as in V1
};
