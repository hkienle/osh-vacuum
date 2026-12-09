// test_battery.c – The charge estimate of the battery service against the plant (services/battery.h): the resting
// voltage on the Li-ion curve, held under load and for a while after, filtered towards a new resting value, the cell
// count and empty voltage from the safety settings, USB power only, the `battery` node and the `sys` frame.
#include <math.h>
#include <string.h>

#include "cJSON.h"
#include "graph_env.h"
#include "link/telemetry.h"
#include "services/battery.h"
#include "services/motor.h"
#include "services/safety.h"
#include "sim_harness.h"
#include "unity.h"

void setUp( void ) { harnessSetUp(); }

void tearDown( void ) { harnessTearDown(); }

static bool isRunning( void ) { return MOTOR_RUNNING == motorState(); }
static bool isLight( void ) {

  battery_t b;
  batteryGet( &b );
  return b.current <= 2.0f;
}

static battery_t reading( void ) {

  battery_t b;
  batteryGet( &b );
  return b;
}

// Trigger runs the motor at 80 % (about 9 A in the plant, 0.45 V sag); `bat` is the battery node.
static void loadRig( void ) {

  harnessLoad( "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'trig','type':'button'},"
               "{'id':'speed','type':'const_num','params':{'value':80}},{'id':'motor','type':'motor',"
               "'params':{'ramp_up_s':0}},{'id':'bat','type':'battery'}],"
               "'links':[['trig.down','motor.enable'],['speed.out','motor.speed']]}" );
  harnessRun( 300 );
}

static void setCells( uint8_t t_cells, float t_emptyV ) {

  safety_limits_t l;
  safetyGetLimits( &l );
  l.cells    = t_cells;
  l.cellMinV = t_emptyV;
  safetySetLimits( &l );
}

static void test_resting_voltage_on_the_curve( void ) {

  loadRig();
  battery_t b = reading();
  TEST_ASSERT_EQUAL_UINT8( 6, b.cells );          // 24 V detected at rest
  TEST_ASSERT_FLOAT_WITHIN( 0.5f, 88.0f, b.soc );  // 4.0 V per cell
  TEST_ASSERT_FLOAT_WITHIN( 0.5f, 88.0f, graphEnvValue( "bat.percent" ).num );
  TEST_ASSERT_TRUE( graphEnvValue( "bat.percent" ).valid );
}

static void test_held_under_load_then_filtered( void ) {

  loadRig();
  harnessButton( BTN_TRIG, true );
  TEST_ASSERT_NOT_EQUAL( UINT32_MAX, harnessRunUntil( isRunning, 1000 ) );
  harnessRun( 1000 );
  battery_t b = reading();
  TEST_ASSERT_TRUE( b.current > 2.0f );
  TEST_ASSERT_TRUE_MESSAGE( b.voltage < 23.7f, "the plant sags under load" );
  TEST_ASSERT_FLOAT_WITHIN( 0.5f, 88.0f, b.soc );  // a sagged 3.92 V per cell would read 79 %
  plantCfg()->batteryV = 22.8f;                     // 3.8 V per cell at rest: 61 %
  harnessRun( 2000 );
  TEST_ASSERT_FLOAT_WITHIN( 0.5f, 88.0f, reading().soc );
  harnessButton( BTN_TRIG, false );
  TEST_ASSERT_NOT_EQUAL( UINT32_MAX, harnessRunUntil( isLight, 5000 ) );
  harnessRun( 2500 );
  TEST_ASSERT_FLOAT_WITHIN_MESSAGE( 0.5f, 88.0f, reading().soc, "held for 3 s after the load" );
  harnessRun( 5000 );
  float mid = reading().soc;
  TEST_ASSERT_TRUE_MESSAGE( mid < 80.0f && mid > 62.0f, "on its way down, not a jump" );
  harnessRun( 25000 );
  TEST_ASSERT_FLOAT_WITHIN( 1.0f, 61.2f, reading().soc );
}

static void test_cells_and_empty_from_the_settings( void ) {

  loadRig();
  setCells( 7, 3.0f );
  harnessRun( 100 );
  battery_t b = reading();
  TEST_ASSERT_EQUAL_UINT8( 7, b.cells );
  TEST_ASSERT_FLOAT_WITHIN_MESSAGE( 0.5f, 9.6f, b.soc, "starts again at once: 3.43 V per cell" );
  setCells( 0, 3.3f );
  harnessRun( 100 );
  b = reading();
  TEST_ASSERT_EQUAL_UINT8( 6, b.cells );
  TEST_ASSERT_FLOAT_WITHIN_MESSAGE( 0.5f, 87.1f, b.soc, "3.3 V per cell reads 0 %" );
}

static void test_usb_only_has_no_charge( void ) {

  loadRig();
  plantCfg()->batteryV = 0;
  harnessRun( 200 );
  battery_t b = reading();
  TEST_ASSERT_FALSE( b.onBattery );
  TEST_ASSERT_TRUE( isnan( b.soc ) );
  TEST_ASSERT_FALSE( graphEnvValue( "bat.percent" ).valid );
  plantCfg()->batteryV = 16.0f;  // another pack: 4S, detected again
  harnessRun( 200 );
  b = reading();
  TEST_ASSERT_EQUAL_UINT8( 4, b.cells );
  TEST_ASSERT_FLOAT_WITHIN( 0.5f, 88.0f, b.soc );
}

static void test_sys_frame_carries_the_estimate( void ) {

  loadRig();
  char   buf[2048];
  size_t n = telemetrySysFrame( buf, sizeof buf - 1 );
  TEST_ASSERT_GREATER_THAN( 0, n );
  buf[n]           = '\0';
  cJSON *       f   = cJSON_Parse( buf );
  const cJSON * bat = cJSON_GetObjectItem( f, "bat" );
  TEST_ASSERT_EQUAL_STRING( "bat", cJSON_GetStringValue( cJSON_GetObjectItem( bat, "src" ) ) );
  TEST_ASSERT_FLOAT_WITHIN( 0.5, 88.0, cJSON_GetNumberValue( cJSON_GetObjectItem( bat, "soc" ) ) );
  TEST_ASSERT_EQUAL_INT( 6, (int)cJSON_GetNumberValue( cJSON_GetObjectItem( bat, "cells" ) ) );
  cJSON_Delete( f );
  plantCfg()->batteryV = 0;
  harnessRun( 200 );
  n      = telemetrySysFrame( buf, sizeof buf - 1 );
  buf[n] = '\0';
  f      = cJSON_Parse( buf );
  bat    = cJSON_GetObjectItem( f, "bat" );
  TEST_ASSERT_EQUAL_STRING( "usb", cJSON_GetStringValue( cJSON_GetObjectItem( bat, "src" ) ) );
  TEST_ASSERT_NULL( cJSON_GetObjectItem( bat, "soc" ) );
  TEST_ASSERT_NULL( cJSON_GetObjectItem( bat, "cells" ) );
  cJSON_Delete( f );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_resting_voltage_on_the_curve );
  RUN_TEST( test_held_under_load_then_filtered );
  RUN_TEST( test_cells_and_empty_from_the_settings );
  RUN_TEST( test_usb_only_has_no_charge );
  RUN_TEST( test_sys_frame_carries_the_estimate );
  return UNITY_END();
}
