// test_examples.c – The three example configurations (PLAN §4.8–4.10, §10.1) load without errors on the simulated
// device and behave as described: scripted button presses and replayed Qwiic devices → motor level, brush, LEDs.
#include <string.h>

#include "graph/runtime.h"
#include "services/motor.h"
#include "sim_harness.h"
#include "unity.h"

void setUp( void ) { harnessSetUp(); }

void tearDown( void ) { harnessTearDown(); }

static bool isRunning( void ) { return MOTOR_RUNNING == motorState(); }

static uint32_t px( int t_i ) {

  const uint8_t * grb = &halHostBoard()->leds[t_i * 3];
  return (uint32_t)grb[1] << 16 | (uint32_t)grb[0] << 8 | grb[2];
}

static void press( hal_button_t t_btn ) {

  harnessButton( t_btn, true );
  harnessRun( 60 );
  harnessButton( t_btn, false );
  harnessRun( 60 );
}

static void test_default( void ) {

  harnessLoadFile( "configs/default.json" );
  GRAPH_EXPECT( "speed.value", "30" );
  press( BTN_PLUS );
  press( BTN_PLUS );
  press( BTN_PLUS );  // stays at the last level
  GRAPH_EXPECT( "speed.value", "100" );
  press( BTN_MINUS );
  GRAPH_EXPECT( "speed.value", "60" );
  TEST_ASSERT_EQUAL_HEX32( 0x4D1B00, px( 5 ) );  // #FF5A00 at 30 %: 6 of 10 pixels
  TEST_ASSERT_EQUAL_HEX32( 0, px( 6 ) );
  TEST_ASSERT_FALSE( halHostBoard()->motorEn );
  harnessButton( BTN_TRIG, true );
  TEST_ASSERT_NOT_EQUAL( UINT32_MAX, harnessRunUntil( isRunning, 1000 ) );
  harnessRun( 2000 );
  TEST_ASSERT_FLOAT_WITHIN( 0.5, 60, plantLevel() );
  TEST_ASSERT_TRUE( halHostBoard()->brushEn );
  harnessButton( BTN_TRIG, false );
  harnessRun( 100 );
  TEST_ASSERT_FALSE( halHostBoard()->brushEn );
  TEST_ASSERT_EQUAL_FLOAT( 0, plantLevel() );
}

static void test_laser_input( void ) {

  harnessReplay( "vl6180x", 0, -1, 0x29 );  // a hand at 87 mm
  harnessLoadFile( "configs/laser-input.json" );
  harnessRun( 1500 );
  GRAPH_EXPECT( "laser.distance", "87" );
  TEST_ASSERT_FLOAT_WITHIN( 0.5, 62, graphEnvValue( "smooth.out" ).num );  // 180 → 0 %, 30 → 100 %
  TEST_ASSERT_FALSE( halHostBoard()->motorEn );
  press( BTN_TRIG );  // toggles the run state
  TEST_ASSERT_NOT_EQUAL( UINT32_MAX, harnessRunUntil( isRunning, 1000 ) );
  harnessRun( 1000 );
  TEST_ASSERT_FLOAT_WITHIN( 0.5, 62, plantLevel() );
  press( BTN_TRIG );
  harnessRun( 50 );
  TEST_ASSERT_EQUAL( MOTOR_STOPPING, motorState() );
}

static void test_laser_input_without_target( void ) {

  harnessReplay( "vl6180x", 1, -1, 0x29 );  // nothing in range: the sensor output is invalid
  harnessLoadFile( "configs/laser-input.json" );
  press( BTN_TRIG );
  harnessRun( 1500 );
  GRAPH_EXPECT( "laser.distance", "null" );
  GRAPH_EXPECT( "idle.out", "0" );  // fallback to 0 %
  TEST_ASSERT_FALSE( halHostBoard()->motorEn );
}

static void test_encoder_and_temperature( void ) {

  harnessReplay( "seesaw_encoder", 0, -1, 0x36 );  // position 5, button held: one toggle
  harnessReplay( "sht40", 0, -1, 0x44 );           // 25 °C
  harnessLoadFile( "configs/encoder-and-temperature.json" );
  harnessRun( 1500 );
  GRAPH_EXPECT( "temp.temperature", "25" );
  GRAPH_EXPECT( "cool.out", "true" );
  GRAPH_EXPECT( "run.state", "true" );
  GRAPH_EXPECT( "speed.value", "30" );  // start value; the position has not moved
  GRAPH_EXPECT( "tint.color", "'#FF5A00'" );
  TEST_ASSERT_NOT_EQUAL( UINT32_MAX, harnessRunUntil( isRunning, 1000 ) );
  harnessRun( 1000 );
  TEST_ASSERT_FLOAT_WITHIN( 0.5, 30, plantLevel() );
  cJSON * hot = cJSON_CreateNumber( 36.5 );  // too warm: the motor stops and the LEDs turn red
  runtimeOverrideSet( "temp.temperature", hot, 2000 );
  cJSON_Delete( hot );
  harnessRun( 50 );
  GRAPH_EXPECT( "cool.out", "false" );
  GRAPH_EXPECT( "tint.color", "'#FF1744'" );
  TEST_ASSERT_EQUAL( MOTOR_STOPPING, motorState() );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_default );
  RUN_TEST( test_laser_input );
  RUN_TEST( test_laser_input_without_target );
  RUN_TEST( test_encoder_and_temperature );
  return UNITY_END();
}
