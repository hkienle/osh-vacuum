// test_safety.c – The safety layer against the plant (PLAN §3.8, §10.1): hard cut on over-current and load-switch
// faults with the source named, soft stops for under-voltage and temperatures, the control watchdog, the INA237
// going silent, the stop latch (also from the three buttons) and the STAT LED codes.
#include <math.h>
#include <string.h>

#include "base/log.h"
#include "graph/runtime.h"
#include "hal_host.h"
#include "services/battery.h"
#include "services/i2cbus.h"
#include "services/motor.h"
#include "services/rails.h"
#include "services/safety.h"
#include "sim_harness.h"
#include "unity.h"

void setUp( void ) { harnessSetUp(); }

void tearDown( void ) { harnessTearDown(); }

static bool isRunning( void ) { return MOTOR_RUNNING == motorState(); }
static bool isOff( void ) { return MOTOR_OFF == motorState(); }
static bool hasFault( safety_fault_t t_f ) { return 0 != ( safetyFaults() & ( 1u << t_f ) ); }

static bool logHas( const char * t_text ) {

  char     line[kLogLineMax];
  uint32_t ms;
  for ( size_t k = 0; k < logCount(); ++k ) {

    if ( logLine( k, line, sizeof line, &ms ) >= 0 && strstr( line, t_text ) ) {

      return true;
    }
  }
  return false;
}

// Trigger runs motor and brush at 80 %, an LED strip and a temperature sensor on the Qwiic bus.
static void loadRig( void ) {

  harnessReplay( "sht40", 0, -1, 0x44 );
  harnessLoad( "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'trig','type':'button'},"
               "{'id':'speed','type':'const_num','params':{'value':80}},{'id':'motor','type':'motor',"
               "'params':{'ramp_up_s':0}},{'id':'brush','type':'brush'},{'id':'leds','type':'led_strip'},"
               "{'id':'temp','type':'drv:sht40','params':{'addr':'0x44'}}],"
               "'links':[['trig.down','motor.enable'],['speed.out','motor.speed'],['trig.down','brush.on'],"
               "['temp.temperature','leds.level']]}" );
}

static void runMotor( void ) {

  harnessButton( BTN_TRIG, true );
  TEST_ASSERT_NOT_EQUAL( UINT32_MAX, harnessRunUntil( isRunning, 1000 ) );
  harnessRun( 1500 );
  TEST_ASSERT_TRUE( halHostBoard()->brushEn );
}

static void test_overcurrent_hard_cut_and_reset( void ) {

  loadRig();
  runMotor();
  uint32_t kills = halHostBoard()->kills;
  plantCfg()->fault = PLANT_FAULT_OVERCURRENT;
  harnessRun( 5 );  // the INA237 alert pulls the line low: the ISR cuts at once
  TEST_ASSERT_GREATER_THAN_UINT32( kills, halHostBoard()->kills );
  TEST_ASSERT_FALSE( halHostBoard()->motorEn );
  TEST_ASSERT_FALSE( halHostBoard()->brushEn );
  harnessRun( 20 );
  TEST_ASSERT_TRUE( hasFault( FAULT_OVERCURRENT ) );
  TEST_ASSERT_EQUAL( MOTOR_FAULT, motorState() );
  TEST_ASSERT_EQUAL_STRING( "fault", safetyStateName() );
  plantCfg()->fault = PLANT_FAULT_NONE;
  harnessRun( 1000 );
  TEST_ASSERT_TRUE_MESSAGE( hasFault( FAULT_OVERCURRENT ), "latched until reset" );
  safetyReset();
  harnessRun( 1000 );
  TEST_ASSERT_FALSE( hasFault( FAULT_OVERCURRENT ) );
  TEST_ASSERT_FALSE_MESSAGE( halHostBoard()->motorEn, "the held trigger must be released first" );
  TEST_ASSERT_FALSE( halHostBoard()->brushEn );
  harnessButton( BTN_TRIG, false );
  harnessRun( 600 );
  runMotor();
}

static void test_lower_current_limit( void ) {

  loadRig();
  safety_limits_t lim;
  safetyGetLimits( &lim );
  lim.currentA = 5.0f;  // 80 % of the plant's 12 A motor draws about 7.7 A
  safetySetLimits( &lim );
  harnessRun( 20 );
  harnessButton( BTN_TRIG, true );
  harnessRun( 3000 );
  TEST_ASSERT_TRUE( hasFault( FAULT_OVERCURRENT ) );
  TEST_ASSERT_FALSE( halHostBoard()->motorEn );
}

static void setCurrentLimits( float t_currentA, float t_peakA, uint16_t t_peakMs ) {

  safety_limits_t lim;
  safetyGetLimits( &lim );
  lim.currentA = t_currentA;
  lim.peakA    = t_peakA;
  lim.peakMs   = t_peakMs;
  safetySetLimits( &lim );
  harnessRun( 20 );  // the io task writes the peak limit to the INA237
}

// The rig draws about 9 A (motor 7.7 A at 80 %, brush 1.5 A); doubling the motor's current gives about 17 A.
static void test_short_overload_is_tolerated( void ) {

  loadRig();
  setCurrentLimits( 12.0f, 30.0f, 500 );
  runMotor();
  plantCfg()->motorA = 24.0f;
  harnessRun( 350 );
  plantCfg()->motorA = 12.0f;
  harnessRun( 1000 );
  TEST_ASSERT_FALSE( hasFault( FAULT_OVERCURRENT ) );
  TEST_ASSERT_TRUE( isRunning() );
  plantCfg()->motorA = 24.0f;  // now for longer than allowed
  harnessRun( 300 );
  TEST_ASSERT_FALSE( hasFault( FAULT_OVERCURRENT ) );
  harnessRun( 400 );
  TEST_ASSERT_TRUE( hasFault( FAULT_OVERCURRENT ) );
  TEST_ASSERT_FALSE( halHostBoard()->motorEn );
  TEST_ASSERT_TRUE( logHas( "Current above the limit of 12 A for" ) );
}

static void test_peak_limit_cuts_at_once( void ) {

  loadRig();
  setCurrentLimits( 12.0f, 15.0f, 2000 );
  runMotor();
  plantCfg()->motorA = 24.0f;
  harnessRun( 5 );  // the INA237 compares every conversion: the alert cuts at once, long before 2 s
  TEST_ASSERT_FALSE( halHostBoard()->motorEn );
  harnessRun( 20 );
  TEST_ASSERT_TRUE( hasFault( FAULT_OVERCURRENT ) );
  TEST_ASSERT_TRUE( logHas( "Current above the peak limit of 15 A" ) );
}

static void test_no_peak_time_cuts_at_the_next_reading( void ) {

  loadRig();
  setCurrentLimits( 12.0f, 30.0f, 0 );
  runMotor();
  plantCfg()->motorA = 24.0f;
  harnessRun( 120 );  // within two readings (50 ms each)
  TEST_ASSERT_TRUE( hasFault( FAULT_OVERCURRENT ) );
}

static void test_peak_limit_not_below_the_current_limit( void ) {

  setCurrentLimits( 20.0f, 10.0f, 9000 );
  safety_limits_t lim;
  safetyGetLimits( &lim );
  TEST_ASSERT_EQUAL_FLOAT( 20.0f, lim.peakA );
  TEST_ASSERT_EQUAL( kSafetyPeakMsMax, lim.peakMs );
  setCurrentLimits( 20.0f, 50.0f, 500 );
  safetyGetLimits( &lim );
  TEST_ASSERT_EQUAL_FLOAT( kSafetyPeakAMax, lim.peakA );
}

static void test_rail_3v3_fault_is_named_and_recovers( void ) {

  loadRig();
  harnessRun( 300 );
  GRAPH_EXPECT( "temp.temperature", "25" );
  plantCfg()->fault = PLANT_FAULT_RAIL_3V3;
  harnessRun( 100 );
  TEST_ASSERT_TRUE( hasFault( FAULT_RAIL_3V3 ) );
  TEST_ASSERT_FALSE( hasFault( FAULT_POWER ) );
  TEST_ASSERT_FALSE( railsOn( RAIL_3V3_EXT ) );
  TEST_ASSERT_TRUE_MESSAGE( railsOn( RAIL_5V_EXT ), "5V_EXT was probed and switched back on" );
  TEST_ASSERT_FALSE( halFaultLineLow() );
  harnessRun( 3000 );
  TEST_ASSERT_EQUAL_INT( NODE_MISSING, harnessNodeState( "temp" ) );
  GRAPH_EXPECT( "temp.temperature", "null" );
  plantCfg()->fault = PLANT_FAULT_NONE;
  safetyReset();
  harnessRun( 1500 );
  TEST_ASSERT_TRUE( railsOn( RAIL_3V3_EXT ) );
  TEST_ASSERT_EQUAL_UINT32( 0, safetyFaults() );
  TEST_ASSERT_EQUAL_INT( NODE_OK, harnessNodeState( "temp" ) );
  GRAPH_EXPECT( "temp.temperature", "25" );
}

static void test_rail_5v_fault( void ) {

  loadRig();
  plantCfg()->fault = PLANT_FAULT_RAIL_5V;
  harnessRun( 100 );
  TEST_ASSERT_TRUE( hasFault( FAULT_RAIL_5V ) );
  TEST_ASSERT_FALSE( railsOn( RAIL_5V_EXT ) );
  TEST_ASSERT_TRUE( railsOn( RAIL_3V3_EXT ) );
  plantCfg()->fault = PLANT_FAULT_NONE;
  safetyReset();
  harnessRun( 20 );
  TEST_ASSERT_TRUE( railsOn( RAIL_5V_EXT ) );
  TEST_ASSERT_EQUAL_UINT32( 0, safetyFaults() );
}

// The V_MOT switch releases the fault line as soon as the ISR cuts motor and brush: named as a power fault, no rail
// is suspected or left off.
static void test_motor_switch_fault_is_not_blamed_on_a_rail( void ) {

  loadRig();
  runMotor();
  plantCfg()->fault = PLANT_FAULT_MOTOR_SWITCH;
  harnessRun( 100 );
  TEST_ASSERT_FALSE( halHostBoard()->motorEn );
  TEST_ASSERT_TRUE( hasFault( FAULT_POWER ) );
  TEST_ASSERT_FALSE( hasFault( FAULT_RAIL_5V ) );
  TEST_ASSERT_FALSE( hasFault( FAULT_RAIL_3V3 ) );
  TEST_ASSERT_TRUE( railsOn( RAIL_5V_EXT ) );
  TEST_ASSERT_TRUE( railsOn( RAIL_3V3_EXT ) );
  TEST_ASSERT_TRUE( logHas( "Fault line: interrupt low, step low, after DIAG low; DIAG 0x" ) );
  TEST_ASSERT_TRUE( logHas( "Fault line released once motor and brush were off" ) );
  harnessRun( 1000 );
  TEST_ASSERT_TRUE_MESSAGE( hasFault( FAULT_POWER ), "latched until reset" );
  plantCfg()->fault = PLANT_FAULT_NONE;
  safetyReset();
  harnessRun( 20 );
  TEST_ASSERT_EQUAL_UINT32( 0, safetyFaults() );
}

// A pulse already over when the ISR reads the line: the cut and the power fault stay as they were, the log says the
// line was high at the interrupt (the hint that it was a glitch, not a load switch).
static void test_fault_line_glitch_is_logged( void ) {

  loadRig();
  runMotor();
  halHostFaultGlitch();
  TEST_ASSERT_FALSE( halHostBoard()->motorEn );
  harnessRun( 100 );
  TEST_ASSERT_TRUE( hasFault( FAULT_POWER ) );
  TEST_ASSERT_FALSE( hasFault( FAULT_STALL ) );
  TEST_ASSERT_TRUE( logHas( "Fault line: interrupt high, step high, after DIAG high; DIAG 0x" ) );
}

// While the safety task waits for the INA237 over I2C, the control task runs and stamps a time newer than the one the
// safety step took before the read. That is no stall (unsigned, the difference used to wrap and latch one).
static host_i2c_fn m_bus;

static err_t slowDiagRead( uint8_t t_addr, const uint8_t * t_w, size_t t_wn, uint8_t * t_r, size_t t_rn ) {

  if ( kI2cInaAddr == t_addr && 1 == t_wn && 0x0B == t_w[0] && t_rn ) {

    halHostAdvanceUs( 2000 );
    safetyControlAlive();
  }
  return m_bus( t_addr, t_w, t_wn, t_r, t_rn );
}

static void test_alive_stamp_during_the_alert_read_is_no_stall( void ) {

  loadRig();
  runMotor();
  m_bus = halHostI2c();
  halHostSetI2c( slowDiagRead );
  plantCfg()->fault = PLANT_FAULT_MOTOR_SWITCH;
  harnessRun( 100 );
  halHostSetI2c( m_bus );
  TEST_ASSERT_TRUE( hasFault( FAULT_POWER ) );
  TEST_ASSERT_FALSE( hasFault( FAULT_STALL ) );
  TEST_ASSERT_EQUAL_UINT32( 0, halHostBoard()->resetRequests );
}

static void test_undervoltage_soft_stop_and_recovery( void ) {

  loadRig();
  harnessRun( 100 );
  battery_t b;
  batteryGet( &b );
  TEST_ASSERT_EQUAL_UINT8( 6, b.cells );  // 24 V at rest
  runMotor();
  plantCfg()->batteryV = 17.0f;  // below 6 × 3.0 V
  harnessRun( 900 );
  TEST_ASSERT_FALSE_MESSAGE( hasFault( FAULT_UNDERVOLTAGE ), "must persist for 1 s" );
  harnessRun( 200 );
  TEST_ASSERT_TRUE( hasFault( FAULT_UNDERVOLTAGE ) );
  TEST_ASSERT_EQUAL( MOTOR_STOPPING, motorState() );  // soft stop: coast-down
  TEST_ASSERT_TRUE( halHostBoard()->motorEn );
  TEST_ASSERT_FALSE( halHostBoard()->brushEn );
  plantCfg()->batteryV = 19.0f;  // recovered, but not by 0.3 V per cell
  harnessRun( 500 );
  TEST_ASSERT_TRUE( hasFault( FAULT_UNDERVOLTAGE ) );
  plantCfg()->batteryV = 20.0f;
  harnessRun( 200 );
  TEST_ASSERT_FALSE( hasFault( FAULT_UNDERVOLTAGE ) );
  harnessRunUntil( isOff, 5000 );
  harnessRun( 1000 );
  TEST_ASSERT_FALSE_MESSAGE( halHostBoard()->motorEn, "no restart while the request is held" );
  harnessButton( BTN_TRIG, false );
  harnessRun( 100 );
  runMotor();
}

static void test_temperatures( void ) {

  loadRig();
  runMotor();
  plantCfg()->ntcC = 85.0f;
  harnessRun( 300 );
  TEST_ASSERT_TRUE( hasFault( FAULT_OVERTEMP ) );
  TEST_ASSERT_EQUAL( MOTOR_STOPPING, motorState() );
  plantCfg()->ntcC = 75.0f;
  harnessRun( 300 );
  TEST_ASSERT_TRUE( hasFault( FAULT_OVERTEMP ) );  // hysteresis 10 K
  plantCfg()->ntcC = 68.0f;
  harnessRun( 300 );
  TEST_ASSERT_FALSE( hasFault( FAULT_OVERTEMP ) );
  plantCfg()->ntcC = NAN;  // no probe: no check
  harnessRun( 300 );
  TEST_ASSERT_EQUAL_UINT32( 0, safetyFaults() );
  plantCfg()->chipC = 96.0f;
  harnessRun( 1100 );
  TEST_ASSERT_TRUE( hasFault( FAULT_OVERTEMP_BOARD ) );
  plantCfg()->chipC = 80.0f;
  harnessRun( 1100 );
  TEST_ASSERT_FALSE( hasFault( FAULT_OVERTEMP_BOARD ) );
}

static void test_control_watchdog( void ) {

  loadRig();
  runMotor();
  simDeviceStallControl( true );
  harnessRun( 250 );
  TEST_ASSERT_TRUE( halHostBoard()->motorEn );
  harnessRun( 150 );
  TEST_ASSERT_FALSE( halHostBoard()->motorEn );
  TEST_ASSERT_TRUE( hasFault( FAULT_STALL ) );
  TEST_ASSERT_EQUAL_UINT32( 0, halHostBoard()->resetRequests );
  harnessRun( 1800 );
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32( 1, halHostBoard()->resetRequests );  // system reset after 2 s
  simDeviceStallControl( false );
}

static void test_current_sense_lost( void ) {

  loadRig();
  runMotor();
  plantCfg()->inaPresent = false;
  harnessRun( 450 );
  TEST_ASSERT_FALSE( hasFault( FAULT_NO_CURRENT_SENSE ) );
  harnessRun( 200 );
  TEST_ASSERT_TRUE( hasFault( FAULT_NO_CURRENT_SENSE ) );
  TEST_ASSERT_EQUAL( MOTOR_STOPPING, motorState() );
  plantCfg()->inaPresent = true;
  harnessRun( 1500 );
  TEST_ASSERT_FALSE( hasFault( FAULT_NO_CURRENT_SENSE ) );
}

static void test_stop_latch( void ) {

  loadRig();
  runMotor();
  safetyStop();
  harnessRun( 20 );
  TEST_ASSERT_EQUAL( MOTOR_STOPPING, motorState() );
  TEST_ASSERT_EQUAL_STRING( "stopped", safetyStateName() );
  harnessButton( BTN_TRIG, false );
  harnessRun( 4000 );
  harnessButton( BTN_TRIG, true );
  harnessRun( 600 );
  TEST_ASSERT_FALSE( halHostBoard()->motorEn );
  safetyReset();
  harnessButton( BTN_TRIG, false );
  harnessRun( 50 );
  runMotor();
  harnessButton( BTN_PLUS, true );  // all three buttons for 1 s
  harnessButton( BTN_MINUS, true );
  harnessRun( 900 );
  TEST_ASSERT_FALSE( safetyStopped() );
  harnessRun( 200 );
  TEST_ASSERT_TRUE( safetyStopped() );
}

static void test_status_led_codes( void ) {

  harnessRun( 50 );
  TEST_ASSERT_TRUE( halHostBoard()->statLed );  // running: steady
  plantCfg()->ntcC = 90.0f;
  harnessRun( 300 );
  int on = 0;
  for ( int k = 0; k < 150; ++k ) {  // one 1.5 s period of the fault code

    harnessRun( 10 );
    on += halHostBoard()->statLed;
  }
  TEST_ASSERT_INT_WITHIN( 3, 24, on );  // 2 × 120 ms
  harnessLoad( "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'s','type':'status_led','params':{'blink_hz':0}},"
               "{'id':'c','type':'const_bool','params':{'value':false}}],'links':[['c.out','s.on']]}" );
  harnessRun( 100 );
  TEST_ASSERT_FALSE( halHostBoard()->statLed );  // the node owns it now
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_overcurrent_hard_cut_and_reset );
  RUN_TEST( test_lower_current_limit );
  RUN_TEST( test_short_overload_is_tolerated );
  RUN_TEST( test_peak_limit_cuts_at_once );
  RUN_TEST( test_no_peak_time_cuts_at_the_next_reading );
  RUN_TEST( test_peak_limit_not_below_the_current_limit );
  RUN_TEST( test_rail_3v3_fault_is_named_and_recovers );
  RUN_TEST( test_rail_5v_fault );
  RUN_TEST( test_motor_switch_fault_is_not_blamed_on_a_rail );
  RUN_TEST( test_fault_line_glitch_is_logged );
  RUN_TEST( test_alive_stamp_during_the_alert_read_is_no_stall );
  RUN_TEST( test_undervoltage_soft_stop_and_recovery );
  RUN_TEST( test_temperatures );
  RUN_TEST( test_control_watchdog );
  RUN_TEST( test_current_sense_lost );
  RUN_TEST( test_stop_latch );
  RUN_TEST( test_status_led_codes );
  return UNITY_END();
}
