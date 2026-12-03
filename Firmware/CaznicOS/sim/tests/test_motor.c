// test_motor.c – Motor sequencing against the plant (PLAN §3.8c, §10.1): start, ramps, coast-down and switch-off
// rules (MOT_EN drops only at tacho < 50 rpm or after the timeout, never pulses), protocols, preview inhibit and
// hot swaps of the running motor node.
#include <math.h>
#include <string.h>

#include "base/json.h"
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

static void test_unavailable_protocol_reports_unsupported( void ) {

  loadSimple( "{'protocol':'xiaomi'}", 50 );
  TEST_ASSERT_EQUAL_INT( NODE_ERROR, harnessNodeState( "motor" ) );
  const graph_t * g = runtimeGraph();
  TEST_ASSERT_EQUAL_STRING( "unsupported", g->nodes[graphFindNode( g, "motor" )].err.code );
  harnessButton( BTN_TRIG, true );
  harnessRun( 500 );
  TEST_ASSERT_FALSE( halHostBoard()->motorEn );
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
  safetyArm( true );
  TEST_ASSERT_LESS_OR_EQUAL_UINT32( 400, harnessRunUntil( isRunning, 1000 ) );
  TEST_ASSERT_EQUAL_INT( NODE_OK, harnessNodeState( "motor" ) );
  safetyArm( false );
  harnessRunUntil( isStopping, 100 );
  safetyArm( true );  // the inhibit is no fault: the held request runs again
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

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_default_config_start_run_stop );
  RUN_TEST( test_request_during_coast_down_keeps_mot_en );
  RUN_TEST( test_coast_down_timeouts );
  RUN_TEST( test_minimum_off_time );
  RUN_TEST( test_servo_protocol );
  RUN_TEST( test_pwm_ranges_and_invert );
  RUN_TEST( test_unavailable_protocol_reports_unsupported );
  RUN_TEST( test_preview_inhibit_and_arm );
  RUN_TEST( test_hot_swap_keeps_running );
  RUN_TEST( test_invalid_speed_stops );
  RUN_TEST( test_logic_level_holds_5v_rail );
  return UNITY_END();
}
