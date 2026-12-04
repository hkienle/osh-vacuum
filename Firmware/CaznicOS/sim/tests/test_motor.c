// test_motor.c – Motor sequencing against the plant (PLAN §3.8c, §10.1): start, ramps, coast-down and switch-off
// rules (MOT_EN drops only at tacho < 50 rpm or after the timeout, never pulses), protocols, preview inhibit and
// hot swaps of the running motor node.
#include <math.h>
#include <string.h>

#include "base/json.h"
#include "base/log.h"
#include "driver/drv_node.h"
#include "graph/menu.h"
#include "graph/runtime.h"
#include "services/motor.h"
#include "services/rails.h"
#include "services/safety.h"
#include "sim_harness.h"
#include "unity.h"

void setUp( void ) { harnessSetUp(); }

void tearDown( void ) { harnessTearDown(); }

static bool isPowered( void ) { return halHostBoard()->motorEn; }
static bool isRunning( void ) { return MOTOR_RUNNING == motorState(); }
static bool isStopping( void ) { return MOTOR_STOPPING == motorState(); }
static bool isOff( void ) { return MOTOR_OFF == motorState(); }

// Trigger held, constant speed: the simplest graph that runs the motor.
static void loadSimple( const char * t_motorParams, float t_speed ) {

  char json[640];
  snprintf( json, sizeof json,
            "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'trig','type':'button'},"
            "{'id':'speed','type':'const_num','params':{'value':%g}},{'id':'motor','type':'motor','params':%s}],"
            "'links':[['trig.down','motor.enable'],['speed.out','motor.speed']]}",
            (double)t_speed, t_motorParams );
  harnessLoad( json );
}

static void press( hal_button_t t_btn ) {

  harnessButton( t_btn, true );
  harnessRun( 50 );
  harnessButton( t_btn, false );
  harnessRun( 50 );
}

static void test_default_config_start_run_stop( void ) {

  press( BTN_PLUS );
  GRAPH_EXPECT( "speed.value", "60" );
  harnessMotEnEdges();
  harnessButton( BTN_TRIG, true );
  TEST_ASSERT_LESS_OR_EQUAL_UINT32( 40, harnessRunUntil( isPowered, 100 ) );
  TEST_ASSERT_EQUAL( MOTOR_STARTING, motorState() );
  TEST_ASSERT_EQUAL( MOTSIG_PWM, halHostBoard()->sigMode );
  TEST_ASSERT_EQUAL_FLOAT( 0, halHostBoard()->pwmDuty );  // idle while the soft start runs
  uint32_t t = harnessRunUntil( isRunning, 400 );
  TEST_ASSERT_TRUE( t >= 280 && t <= 320 );
  harnessRun( 250 );  // ramp_up_s 0.5: 60 % after 0.3 s
  TEST_ASSERT_FLOAT_WITHIN( 15, 50, graphEnvValue( "motor.level" ).num );
  harnessRun( 100 );
  GRAPH_EXPECT( "motor.level", "60" );
  TEST_ASSERT_FLOAT_WITHIN( 1e-4, 0.6, halHostBoard()->pwmDuty );
  TEST_ASSERT_EQUAL_FLOAT( 1000, halHostBoard()->pwmFreqHz );
  TEST_ASSERT_TRUE( halHostBoard()->brushEn );
  GRAPH_EXPECT( "motor.running", "true" );
  harnessRun( 2500 );
  TEST_ASSERT_FLOAT_WITHIN( 500, 18000, plantRpm() );
  TEST_ASSERT_FLOAT_WITHIN( 600, plantRpm(), graphEnvValue( "motor.rpm" ).num );
  harnessButton( BTN_TRIG, false );
  TEST_ASSERT_LESS_OR_EQUAL_UINT32( 40, harnessRunUntil( isStopping, 100 ) );
  TEST_ASSERT_EQUAL_FLOAT( 0, halHostBoard()->pwmDuty );
  TEST_ASSERT_TRUE( halHostBoard()->motorEn );  // coasting: MOT_EN stays on
  TEST_ASSERT_FALSE( halHostBoard()->brushEn );
  t = harnessRunUntil( isOff, 8000 );
  TEST_ASSERT_TRUE_MESSAGE( t > 2000 && t < 4000, "switch-off follows the tacho" );
  TEST_ASSERT_LESS_THAN_FLOAT( 50, plantRpm() );
  TEST_ASSERT_FALSE( halHostBoard()->motorEn );
  TEST_ASSERT_EQUAL_UINT32( 2, harnessMotEnEdges() );
}

static void test_request_during_coast_down_keeps_mot_en( void ) {

  loadSimple( "{}", 80 );
  harnessMotEnEdges();
  harnessButton( BTN_TRIG, true );
  harnessRunUntil( isRunning, 1000 );
  harnessRun( 1000 );
  harnessButton( BTN_TRIG, false );
  harnessRunUntil( isStopping, 100 );
  harnessRun( 500 );
  harnessButton( BTN_TRIG, true );
  TEST_ASSERT_LESS_OR_EQUAL_UINT32( 40, harnessRunUntil( isRunning, 100 ) );
  harnessRun( 500 );
  TEST_ASSERT_EQUAL_UINT32( 1, harnessMotEnEdges() );  // switched on once, never pulsed
}

static void test_coast_down_timeouts( void ) {

  plantCfg()->tacho = false;  // no tacho wire: 3 s
  loadSimple( "{}", 50 );
  harnessButton( BTN_TRIG, true );
  harnessRunUntil( isRunning, 1000 );
  harnessRun( 500 );
  GRAPH_EXPECT( "motor.rpm", "null" );
  harnessButton( BTN_TRIG, false );
  harnessRunUntil( isStopping, 100 );
  uint32_t t = harnessRunUntil( isOff, 10000 );
  TEST_ASSERT_UINT32_WITHIN( 30, kMotorCoastNoTachoMs, t );

  plantCfg()->tacho    = true;  // tacho seen, but the motor coasts for ages: 8 s
  plantCfg()->inertiaS = 30.0f;
  harnessRun( kMotorMinOffMs );
  harnessButton( BTN_TRIG, true );
  harnessRunUntil( isRunning, 1000 );
  harnessRun( 1000 );
  harnessButton( BTN_TRIG, false );
  harnessRunUntil( isStopping, 100 );
  t = harnessRunUntil( isOff, 10000 );
  TEST_ASSERT_UINT32_WITHIN( 30, kMotorCoastTachoMs, t );
  TEST_ASSERT_GREATER_THAN_FLOAT( 50, plantRpm() );
}

static void test_minimum_off_time( void ) {

  plantCfg()->inertiaS = 0.05f;
  loadSimple( "{}", 50 );
  harnessButton( BTN_TRIG, true );
  harnessRunUntil( isRunning, 1000 );
  harnessRun( 200 );
  harnessButton( BTN_TRIG, false );
  harnessRunUntil( isOff, 4000 );
  harnessButton( BTN_TRIG, true );
  uint32_t t = harnessRunUntil( isPowered, 1000 );
  TEST_ASSERT_TRUE( t >= kMotorMinOffMs - 30 && t <= kMotorMinOffMs + 30 );
}

static void test_servo_protocol( void ) {

  loadSimple( "{'protocol':'servo'}", 100 );
  harnessButton( BTN_TRIG, true );
  harnessRunUntil( isPowered, 100 );
  TEST_ASSERT_EQUAL_FLOAT( 50, halHostBoard()->pwmFreqHz );
  TEST_ASSERT_FLOAT_WITHIN( 1e-5, 0.05, halHostBoard()->pwmDuty );  // 1000 µs at 50 Hz: arming pulse
  uint32_t t = harnessRunUntil( isRunning, 3000 );
  TEST_ASSERT_UINT32_WITHIN( 30, kMotorSoftStartMs + 1500, t );
  harnessRun( 600 );
  TEST_ASSERT_FLOAT_WITHIN( 1e-5, 0.10, halHostBoard()->pwmDuty );  // 2000 µs
  TEST_ASSERT_FLOAT_WITHIN( 1, 100, plantLevel() );
}

static void test_pwm_ranges_and_invert( void ) {

  loadSimple( "{'duty_min':20,'duty_max':80,'invert':true,'ramp_up_s':0,'max_speed':50}", 100 );
  harnessButton( BTN_TRIG, true );
  harnessRunUntil( isPowered, 100 );
  TEST_ASSERT_EQUAL_FLOAT( 1.0f, halHostBoard()->pwmDuty );  // idle, inverted
  harnessRunUntil( isRunning, 1000 );
  harnessRun( 20 );
  GRAPH_EXPECT( "motor.level", "50" );                                // limited by max_speed
  TEST_ASSERT_FLOAT_WITHIN( 1e-4, 0.5, halHostBoard()->pwmDuty );    // 1 − (20 + 50 % of 60) %
}

// Xiaomi frames as the V1 firmware built them (Firmware/v1/src/motor_xiaomi_g, which ran the ESC): mode mid (2) at
// speed 300, eco (1) at 150, boost (3) at 550. The stop CTRL repeats the last running mode with the run bit off.
static const uint8_t kCtrlMid[]       = { 0xAC, 0x03, 0x07, 0x02, 0x55, 0x02, 0x00, 0x02, 0x00, 0x00, 0x00, 0x65 };
static const uint8_t kSetpMid[]       = { 0xAC, 0x01, 0x03, 0x02, 0x01, 0x2C, 0x00, 0x33 };
static const uint8_t kCtrlEco[]       = { 0xAC, 0x03, 0x07, 0x01, 0x55, 0x02, 0x00, 0x02, 0x00, 0x00, 0x00, 0x64 };
static const uint8_t kSetpEco[]       = { 0xAC, 0x01, 0x03, 0x01, 0x00, 0x96, 0x00, 0x9B };
static const uint8_t kCtrlBoost[]     = { 0xAC, 0x03, 0x07, 0x03, 0x55, 0x02, 0x00, 0x02, 0x00, 0x00, 0x00, 0x66 };
static const uint8_t kSetpBoost[]     = { 0xAC, 0x01, 0x03, 0x03, 0x02, 0x26, 0x00, 0x2F };
static const uint8_t kCtrlStopEco[]   = { 0xAC, 0x03, 0x07, 0x01, 0x55, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x62 };
static const uint8_t kCtrlStopMid[]   = { 0xAC, 0x03, 0x07, 0x02, 0x55, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x63 };
static const uint8_t kCtrlStopBoost[] = { 0xAC, 0x03, 0x07, 0x03, 0x55, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x64 };
static const uint8_t kSetpStop[]      = { 0xAC, 0x01, 0x03, 0x00, 0x00, 0x00, 0x00, 0x04 };

// One write to the motor UART: where its bytes start in uartTx and when it went out.
typedef struct {
  const uint8_t * bytes;
  size_t          len;
  uint32_t        ms;
} xg_frame_t;

enum { kXgFramesMax = 64 };  // = host_board_t.uartTxMs

// Cuts the motor UART stream into frames (the wake byte FE alone, AC frames by their length byte) and fails when it is
// not made of whole frames. Each write is one frame, so frame k went out at uartTxMs[k].
static size_t xgFrames( xg_frame_t * t_out ) {

  const host_board_t * b = halHostBoard();
  size_t               n = 0;
  for ( size_t k = 0; k < b->uartTxN && n < kXgFramesMax; ) {

    size_t len = 0xFE == b->uartTx[k] ? 1 : ( 0xAC == b->uartTx[k] && k + 2 < b->uartTxN ) ? (size_t)b->uartTx[k + 2] + 5 : 0;
    TEST_ASSERT_TRUE_MESSAGE( len && k + len <= b->uartTxN, "the motor UART stream is not made of whole frames" );
    t_out[n] = (xg_frame_t){ b->uartTx + k, len, b->uartTxMs[n] };
    ++n;
    k += len;
  }
  TEST_ASSERT_EQUAL_UINT( b->uartWrites, n );
  return n;
}

static bool sameFrame( const uint8_t * t_want, size_t t_n, const xg_frame_t * t_got ) {

  return t_n == t_got->len && 0 == memcmp( t_want, t_got->bytes, t_n );
}

static void expectFrame( const uint8_t * t_want, size_t t_n, const xg_frame_t * t_got ) {

  TEST_ASSERT_EQUAL_UINT( t_n, t_got->len );
  TEST_ASSERT_EQUAL_HEX8_ARRAY( t_want, t_got->bytes, t_n );
}

static size_t countWakes( const xg_frame_t * t_f, size_t t_n ) {

  size_t wakes = 0;
  for ( size_t k = 0; k < t_n; ++k ) {

    wakes += 1 == t_f[k].len;
  }
  return wakes;
}

// The last six frames are the stop sequence with t_ctrlStop, timed as in motor_xiaomi.c: SETP 30 ms after each CTRL,
// the next CTRL 75 ms after each SETP (80 on the 10 ms tick). Returns the first of them.
static const xg_frame_t * expectStop( const xg_frame_t * t_f, size_t t_n, const uint8_t * t_ctrlStop ) {

  TEST_ASSERT_TRUE( t_n >= 6 );
  const xg_frame_t * stop = t_f + t_n - 6;
  for ( int k = 0; k < 3; ++k ) {

    expectFrame( t_ctrlStop, sizeof kCtrlStopMid, &stop[2 * k] );
    expectFrame( kSetpStop, sizeof kSetpStop, &stop[2 * k + 1] );
    TEST_ASSERT_EQUAL_UINT32( 30, stop[2 * k + 1].ms - stop[2 * k].ms );
    if ( k ) {

      TEST_ASSERT_EQUAL_UINT32( 80, stop[2 * k].ms - stop[2 * k - 1].ms );
    }
  }
  return stop;
}

// After every frame from t_from on: running frames of mode mid only, the first of them a CTRL.
static void expectRunningFrom( const xg_frame_t * t_f, size_t t_from, size_t t_n ) {

  TEST_ASSERT_TRUE( t_n >= t_from + 2 );
  expectFrame( kCtrlMid, sizeof kCtrlMid, &t_f[t_from] );
  for ( size_t k = t_from; k < t_n; ++k ) {

    TEST_ASSERT_TRUE( sameFrame( kCtrlMid, sizeof kCtrlMid, &t_f[k] ) || sameFrame( kSetpMid, sizeof kSetpMid, &t_f[k] ) );
  }
}

// Runs the Xiaomi protocol at t_speed until the first frames are out.
static void runXiaomi( float t_speed ) {

  loadSimple( "{'protocol':'xiaomi'}", t_speed );
  harnessButton( BTN_TRIG, true );
  harnessRunUntil( isRunning, 1000 );
  harnessRun( 200 );
}

static void setMaxSpeed( double t_value ) {

  problem_t  items[4];
  problems_t p;
  uint32_t   gen;
  problemsInit( &p, items, 4 );
  cJSON * v = cJSON_CreateNumber( t_value );
  TEST_ASSERT_EQUAL_STRING( "ok", errName( runtimeParam( "motor", "max_speed", v, &p, &gen ) ) );
  cJSON_Delete( v );
}

static void test_xiaomi_frames_and_timing( void ) {

  const host_board_t * b = halHostBoard();
  xg_frame_t           f[kXgFramesMax];
  loadSimple( "{'protocol':'xiaomi'}", 50 );
  harnessButton( BTN_TRIG, true );
  harnessRunUntil( isPowered, 100 );
  uint32_t poweredAt = halNowMs();
  TEST_ASSERT_EQUAL( MOTSIG_UART, b->sigMode );
  TEST_ASSERT_EQUAL_UINT32( 9600, b->uartBaud );
  TEST_ASSERT_EQUAL( 'E', b->uartParity );
  harnessRunUntil( isRunning, 1000 );
  uint32_t runAt = halNowMs();
  TEST_ASSERT_UINT32_WITHIN( 20, 300, runAt - poweredAt );  // the soft start only: no extra arm time (V1 had none)
  TEST_ASSERT_EQUAL_UINT( 0, b->uartTxN );                  // nothing while V_MOT ramps up
  harnessRun( 300 );
  // the wake byte at once, then CTRL and SETP alternating with V1's gaps on the wire (start to start)
  size_t n = xgFrames( f );
  TEST_ASSERT_TRUE( n >= 6 );
  TEST_ASSERT_EQUAL_UINT( 1, f[0].len );
  TEST_ASSERT_EQUAL_HEX8( 0xFE, f[0].bytes[0] );
  TEST_ASSERT_UINT32_WITHIN( 10, runAt, f[0].ms );
  expectFrame( kCtrlMid, sizeof kCtrlMid, &f[1] );
  expectFrame( kSetpMid, sizeof kSetpMid, &f[2] );
  expectFrame( kCtrlMid, sizeof kCtrlMid, &f[3] );
  expectFrame( kSetpMid, sizeof kSetpMid, &f[4] );
  expectFrame( kCtrlMid, sizeof kCtrlMid, &f[5] );
  TEST_ASSERT_EQUAL_UINT32( 30, f[1].ms - f[0].ms );  // wake → CTRL (V1 26 ms)
  TEST_ASSERT_EQUAL_UINT32( 40, f[2].ms - f[1].ms );  // CTRL → SETP (V1 39 ms: 25 ms after a 13.75 ms CTRL)
  TEST_ASSERT_EQUAL_UINT32( 60, f[3].ms - f[2].ms );  // SETP → CTRL (V1 59 ms: 50 ms after a 9.2 ms SETP)
  TEST_ASSERT_EQUAL_UINT32( 40, f[4].ms - f[3].ms );
  TEST_ASSERT_EQUAL_UINT32( 60, f[5].ms - f[4].ms );
  // release: CTRL with the run bit off at once (mode byte = the last running mode), then the stop sequence; then
  // silence while the motor coasts down
  harnessButton( BTN_TRIG, false );
  uint32_t releasedAt = halNowMs();
  harnessRun( 400 );
  n                       = xgFrames( f );
  const xg_frame_t * stop = expectStop( f, n, kCtrlStopMid );
  TEST_ASSERT_UINT32_WITHIN( 20, releasedAt, stop[0].ms );  // the stop starts at once
  for ( const xg_frame_t * g = f; g < stop; ++g ) {

    TEST_ASSERT_TRUE( g->ms <= stop[0].ms );  // no running frame after the stop began
  }
  size_t bytes = b->uartTxN;
  harnessRun( 500 );
  TEST_ASSERT_EQUAL_UINT( bytes, b->uartTxN );
  TEST_ASSERT_TRUE( isStopping() );
}

// The level picks the mode at once (no ramp through eco and mid), and the stop CTRL repeats that mode.
static void test_xiaomi_levels( void ) {

  xg_frame_t f[kXgFramesMax];
  runXiaomi( 20 );  // below eco_below (34)
  TEST_ASSERT_TRUE( xgFrames( f ) >= 3 );
  expectFrame( kCtrlEco, sizeof kCtrlEco, &f[1] );
  expectFrame( kSetpEco, sizeof kSetpEco, &f[2] );
  harnessButton( BTN_TRIG, false );
  harnessRun( 400 );
  expectStop( f, xgFrames( f ), kCtrlStopEco );
  harnessTearDown();
  harnessSetUp();
  runXiaomi( 80 );  // above boost_above (67)
  TEST_ASSERT_TRUE( xgFrames( f ) >= 3 );
  expectFrame( kCtrlBoost, sizeof kCtrlBoost, &f[1] );
  expectFrame( kSetpBoost, sizeof kSetpBoost, &f[2] );
  harnessButton( BTN_TRIG, false );
  harnessRun( 400 );
  expectStop( f, xgFrames( f ), kCtrlStopBoost );
}

// Pressing again during the stop sequence: the stop ends, frames resume at once with a running CTRL, no second wake.
static void test_xiaomi_resume_during_stop( void ) {

  xg_frame_t f[kXgFramesMax];
  runXiaomi( 50 );
  harnessButton( BTN_TRIG, false );
  harnessRun( 60 );
  TEST_ASSERT_TRUE( isStopping() );
  size_t before = xgFrames( f );
  TEST_ASSERT_TRUE( sameFrame( kSetpStop, sizeof kSetpStop, &f[before - 1] ) );  // in the middle of the sequence
  harnessButton( BTN_TRIG, true );
  harnessRun( 300 );
  TEST_ASSERT_TRUE( isRunning() );
  size_t n = xgFrames( f );
  expectRunningFrom( f, before, n );
  TEST_ASSERT_EQUAL_UINT( 1, countWakes( f, n ) );
}

// A level of 0 while the motor service stays RUNNING (Maximum speed 0): the stop sequence goes out; a level above 0
// again resumes without a wake byte.
static void test_xiaomi_level_zero_while_running( void ) {

  xg_frame_t f[kXgFramesMax];
  runXiaomi( 50 );
  setMaxSpeed( 0 );
  harnessRun( 400 );
  TEST_ASSERT_TRUE( isRunning() );
  size_t before = xgFrames( f );
  expectStop( f, before, kCtrlStopMid );
  setMaxSpeed( 100 );
  harnessRun( 200 );
  size_t n = xgFrames( f );
  expectRunningFrom( f, before, n );
  TEST_ASSERT_EQUAL_UINT( 1, countWakes( f, n ) );
}

// After a switch-off the ESC boots again on the next start: it gets a new wake byte.
static void test_xiaomi_restart_wakes_again( void ) {

  xg_frame_t f[kXgFramesMax];
  runXiaomi( 50 );
  harnessButton( BTN_TRIG, false );
  harnessRunUntil( isOff, 4000 );
  TEST_ASSERT_EQUAL( MOTSIG_OFF, halHostBoard()->sigMode );
  size_t before = xgFrames( f );
  harnessButton( BTN_TRIG, true );
  harnessRunUntil( isRunning, 3000 );
  uint32_t runAt = halNowMs();
  harnessRun( 100 );
  size_t n = xgFrames( f );
  TEST_ASSERT_EQUAL_UINT( 2, countWakes( f, n ) );
  TEST_ASSERT_EQUAL_UINT( 1, f[before].len );  // the new start begins with it
  TEST_ASSERT_UINT32_WITHIN( 10, runAt, f[before].ms );
  expectFrame( kCtrlMid, sizeof kCtrlMid, &f[before + 1] );
}

// A hard cut (overcurrent) drops MOT_EN in the ISR: no stop sequence follows, the ESC has no power.
static void test_xiaomi_hard_cut_sends_no_stop( void ) {

  xg_frame_t f[kXgFramesMax];
  runXiaomi( 50 );
  size_t before = xgFrames( f );
  plantCfg()->fault = PLANT_FAULT_OVERCURRENT;
  harnessRun( 500 );
  TEST_ASSERT_FALSE( halHostBoard()->motorEn );
  TEST_ASSERT_EQUAL( MOTOR_FAULT, motorState() );
  TEST_ASSERT_EQUAL( MOTSIG_OFF, halHostBoard()->sigMode );
  size_t n = xgFrames( f );
  TEST_ASSERT_TRUE( n <= before + 1 );  // at most the running frame of the tick the ISR cut in
  for ( size_t k = before; k < n; ++k ) {

    TEST_ASSERT_FALSE( sameFrame( kCtrlStopMid, sizeof kCtrlStopMid, &f[k] ) );
    TEST_ASSERT_FALSE( sameFrame( kSetpStop, sizeof kSetpStop, &f[k] ) );
  }
  plantCfg()->fault = PLANT_FAULT_NONE;
}

// Appends t_n bytes to what the motor UART receives.
static void escReplies( const uint8_t * t_buf, size_t t_n ) {

  host_board_t * b = halHostBoard();
  TEST_ASSERT_TRUE( b->uartRxN + t_n <= sizeof b->uartRx );
  memcpy( b->uartRx + b->uartRxN, t_buf, t_n );
  b->uartRxN += t_n;
}

// The newest log line that starts with t_prefix, or "" when there is none.
static const char * logFind( const char * t_prefix ) {

  static char line[kLogLineMax];
  uint32_t    ms;
  for ( size_t k = 0; k < logCount(); ++k ) {

    if ( logLine( k, line, sizeof line, &ms ) >= 0 && 0 == strncmp( line, t_prefix, strlen( t_prefix ) ) ) {

      return line;
    }
  }
  return "";
}

// What the ESC sends back is counted, not used: bytes before the wake byte are dropped (V_MOT coming up); a frame
// counts when its length and sum fit; noise, a stray header before a frame and a frame left unfinished are skipped
// without losing the frame after them; a copy of our own frame counts apart (TX reaching RX). The log shows the first
// reply at once and the counts at the switch-off.
static void test_xiaomi_counts_replies( void ) {

  static const uint8_t kNoise[]      = { 0x00, 0xFF, 0x13 };
  static const uint8_t kStray[]      = { 0x00, 0xFF, 0x13, 0xAC };  // ends with a header that starts nothing
  static const uint8_t kReply[]      = { 0xAC, 0x02, 0x03, 0x10, 0x20, 0x30, 0x00, 0x65 };
  static const uint8_t kBadSum[]     = { 0xAC, 0x02, 0x03, 0x01, 0x00, 0x00, 0x00, 0x00 };
  static const uint8_t kUnfinished[] = { 0xAC, 0x01, 0x20 };  // announces 37 bytes, then nothing more
  loadSimple( "{'protocol':'xiaomi'}", 50 );
  harnessButton( BTN_TRIG, true );
  harnessRunUntil( isPowered, 100 );
  escReplies( kNoise, sizeof kNoise );  // before the wake byte: dropped
  harnessRunUntil( isRunning, 1000 );
  harnessRun( 100 );                    // the first SETP (mid) is out by now
  escReplies( kStray, sizeof kStray );  // 4 bytes
  escReplies( kReply, 4 );              // a frame split across reads ...
  harnessRun( 20 );
  escReplies( kReply + 4, sizeof kReply - 4 );  // ... completes here: 8 bytes
  harnessRun( 20 );
  TEST_ASSERT_EQUAL_STRING( "Xiaomi ESC first reply: AC 02 03 10 20 30 00 65", logFind( "Xiaomi ESC first reply" ) );
  escReplies( kSetpMid, sizeof kSetpMid );  // our own SETP: 8 bytes
  escReplies( kBadSum, sizeof kBadSum );    // the right length, a wrong sum: 8 bytes
  harnessRun( 20 );
  escReplies( kUnfinished, sizeof kUnfinished );  // 3 bytes
  harnessRun( 100 );
  escReplies( kReply, sizeof kReply );  // 8 bytes, counted although the unfinished frame wanted them
  harnessRun( 20 );
  harnessButton( BTN_TRIG, false );
  harnessRun( 4000 );  // coast-down timeout without a tacho, then the switch-off logs the counts
  TEST_ASSERT_TRUE( isOff() );
  TEST_ASSERT_EQUAL_STRING( "Xiaomi ESC replied: 39 bytes, 2 frames; own frames echoed: 1", logFind( "Xiaomi ESC replied" ) );
}

// The echo of the last running CTRL arrives after the stop CTRL went out: it still counts as our own.
static void test_xiaomi_echo_across_the_stop( void ) {

  runXiaomi( 50 );
  harnessButton( BTN_TRIG, false );
  harnessRunUntil( isStopping, 100 );  // the stop CTRL is out
  escReplies( kCtrlMid, sizeof kCtrlMid );
  harnessRun( 20 );
  harnessRunUntil( isOff, 4000 );
  TEST_ASSERT_EQUAL_STRING( "", logFind( "Xiaomi ESC first reply" ) );
  TEST_ASSERT_EQUAL_STRING( "Xiaomi ESC replied: 12 bytes, 0 frames; own frames echoed: 1", logFind( "Xiaomi ESC replied" ) );
}

static void test_preview_inhibit_and_arm( void ) {

  loadSimple( "{'ramp_up_s':0}", 70 );
  safetySetPreview( true );
  harnessButton( BTN_TRIG, true );
  harnessRun( 500 );
  TEST_ASSERT_FALSE( halHostBoard()->motorEn );
  TEST_ASSERT_EQUAL_INT( NODE_DISARMED, harnessNodeState( "motor" ) );
  GRAPH_EXPECT( "motor.level", "70" );  // what it would do
  GRAPH_EXPECT( "motor.running", "false" );
  safetyArm( true );  // a request held through the inhibit must be seen off first, like after a fault
  harnessRun( 500 );
  TEST_ASSERT_FALSE( isRunning() );
  harnessButton( BTN_TRIG, false );
  harnessRun( 50 );
  harnessButton( BTN_TRIG, true );
  TEST_ASSERT_LESS_OR_EQUAL_UINT32( 400, harnessRunUntil( isRunning, 1000 ) );
  TEST_ASSERT_EQUAL_INT( NODE_OK, harnessNodeState( "motor" ) );
  safetyArm( false );
  harnessRunUntil( isStopping, 100 );
  safetyArm( true );
  harnessRun( 100 );
  TEST_ASSERT_FALSE( isRunning() );
  harnessButton( BTN_TRIG, false );
  harnessRun( 50 );
  harnessButton( BTN_TRIG, true );
  TEST_ASSERT_LESS_OR_EQUAL_UINT32( 20, harnessRunUntil( isRunning, 100 ) );
  safetySetPreview( false );
  TEST_ASSERT_FALSE( safetyArmed() );
}

static cJSON * num( double t_v ) { return cJSON_CreateNumber( t_v ); }

static void test_hot_swap_keeps_running( void ) {

  loadSimple( "{'ramp_up_s':0,'ramp_down_s':0}", 80 );
  harnessButton( BTN_TRIG, true );
  harnessRunUntil( isRunning, 1000 );
  harnessRun( 100 );
  harnessMotEnEdges();
  problem_t  items[4];
  problems_t p;
  uint32_t   gen;
  problemsInit( &p, items, 4 );
  cJSON * v = num( 40 );
  TEST_ASSERT_EQUAL_STRING( "ok", errName( runtimeParam( "motor", "max_speed", v, &p, &gen ) ) );
  cJSON_Delete( v );
  harnessRun( 30 );
  GRAPH_EXPECT( "motor.level", "40" );
  loadSimple( "{'ramp_up_s':0,'ramp_down_s':0,'max_speed':40}", 80 );  // same node again: carried
  harnessRun( 100 );
  TEST_ASSERT_TRUE( isRunning() );
  TEST_ASSERT_EQUAL_UINT32( 0, harnessMotEnEdges() );
  loadSimple( "{'protocol':'servo'}", 80 );  // structural: stop with PWM, start again with servo
  TEST_ASSERT_LESS_OR_EQUAL_UINT32( 20, harnessRunUntil( isStopping, 100 ) );
  harnessRunUntil( isOff, 9000 );
  harnessRunUntil( isRunning, 3000 );
  TEST_ASSERT_FLOAT_WITHIN( 1e-5, 50, halHostBoard()->pwmFreqHz );
  TEST_ASSERT_EQUAL_UINT32( 2, harnessMotEnEdges() );
}

static void test_invalid_speed_stops( void ) {

  loadSimple( "{}", 60 );
  harnessButton( BTN_TRIG, true );
  harnessRunUntil( isRunning, 1000 );
  cJSON * null = cJSON_CreateNull();
  TEST_ASSERT_EQUAL_STRING( "ok", errName( runtimeOverrideSet( "motor.speed", null, 1000 ) ) );
  cJSON_Delete( null );
  TEST_ASSERT_LESS_OR_EQUAL_UINT32( 20, harnessRunUntil( isStopping, 100 ) );
}

static void test_logic_level_holds_5v_rail( void ) {

  loadSimple( "{'logic_level':'5'}", 60 );
  TEST_ASSERT_TRUE( railsOn( RAIL_5V_EXT ) );
  harnessLoad( "{'caznic':1,'id':'t','name':'T','nodes':[],'links':[]}" );
  TEST_ASSERT_FALSE( railsOn( RAIL_5V_EXT ) );
  TEST_ASSERT_TRUE( railsOn( RAIL_3V3_EXT ) );  // held while the device is awake
}

static void chord( void ) {

  harnessButton( BTN_PLUS, true );
  harnessButton( BTN_MINUS, true );
  harnessRun( 2100 );
  harnessButton( BTN_PLUS, false );
  harnessButton( BTN_MINUS, false );
  harnessRun( 50 );
}

static uint8_t displayMode( void ) {

  static scr_view_t v;
  const graph_t *   g = runtimeGraph();
  TEST_ASSERT_TRUE( drvNodeView( &g->nodes[graphFindNode( g, "d" )], &v ) );
  return v.mode;
}

// The device menu does not open while the motor runs (the display says why), and keeps it off while open.
static void test_the_device_menu_and_the_motor( void ) {

  harnessReplay( "ssd1306_128x64", 0, -1, 0x3D );  // the menu opens only on a display that works
  harnessLoad( "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'trig','type':'button'},{'id':'on','type':'toggle'},"
               "{'id':'speed','type':'const_num','params':{'value':50}},{'id':'motor','type':'motor'},"
               "{'id':'d','type':'drv:ssd1306_128x64'}],"
               "'links':[['trig.click','on.trigger'],['on.state','motor.enable'],['speed.out','motor.speed']]}" );
  press( BTN_TRIG );
  TEST_ASSERT_TRUE( harnessRunUntil( isRunning, 1000 ) < 1000 );
  harnessButton( BTN_PLUS, true );
  harnessButton( BTN_MINUS, true );
  harnessRun( 2100 );
  TEST_ASSERT_FALSE( menuOpen() );
  TEST_ASSERT_EQUAL_UINT8( SCR_VIEW_NOTE, displayMode() );
  TEST_ASSERT_TRUE( isRunning() );
  harnessButton( BTN_PLUS, false );
  harnessButton( BTN_MINUS, false );
  harnessRun( 3100 );
  TEST_ASSERT_EQUAL_UINT8( SCR_VIEW_SCREEN, displayMode() );  // the note went
  press( BTN_TRIG );
  TEST_ASSERT_TRUE( harnessRunUntil( isOff, 3000 ) < 3000 );
  chord();
  TEST_ASSERT_TRUE( menuOpen() );
  TEST_ASSERT_EQUAL_UINT8( SCR_VIEW_MENU, displayMode() );
  press( BTN_TRIG );  // the menu's key, not the graph's
  harnessRun( 500 );
  TEST_ASSERT_TRUE( isOff() );
  GRAPH_EXPECT( "on.state", "false" );
  chord();
  TEST_ASSERT_FALSE( menuOpen() );
  press( BTN_TRIG );
  TEST_ASSERT_TRUE( harnessRunUntil( isRunning, 1000 ) < 1000 );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_default_config_start_run_stop );
  RUN_TEST( test_request_during_coast_down_keeps_mot_en );
  RUN_TEST( test_coast_down_timeouts );
  RUN_TEST( test_minimum_off_time );
  RUN_TEST( test_servo_protocol );
  RUN_TEST( test_pwm_ranges_and_invert );
  RUN_TEST( test_xiaomi_frames_and_timing );
  RUN_TEST( test_xiaomi_levels );
  RUN_TEST( test_xiaomi_resume_during_stop );
  RUN_TEST( test_xiaomi_level_zero_while_running );
  RUN_TEST( test_xiaomi_restart_wakes_again );
  RUN_TEST( test_xiaomi_hard_cut_sends_no_stop );
  RUN_TEST( test_xiaomi_counts_replies );
  RUN_TEST( test_xiaomi_echo_across_the_stop );
  RUN_TEST( test_preview_inhibit_and_arm );
  RUN_TEST( test_hot_swap_keeps_running );
  RUN_TEST( test_invalid_speed_stops );
  RUN_TEST( test_logic_level_holds_5v_rail );
  RUN_TEST( test_the_device_menu_and_the_motor );
  return UNITY_END();
}
