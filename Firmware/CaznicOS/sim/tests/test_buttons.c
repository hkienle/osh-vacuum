// test_buttons.c – Buttons service and `button` node (PLAN §4.5, §10.1): 20 ms debounce, click and long press,
// virtual presses that expire without refresh, the wake press after deep sleep, and button events.
#include <string.h>

#include "base/events.h"
#include "services/buttons.h"
#include "sim_harness.h"
#include "unity.h"

void setUp( void ) { harnessSetUp(); }

void tearDown( void ) { harnessTearDown(); }

// A button node whose pulses are counted by counters (pulses last one tick, counters keep them).
static void loadCounters( const char * t_button ) {

  char json[640];
  snprintf( json, sizeof json,
            "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'b','type':'button','params':{'button':'%s','long_ms':600}},"
            "{'id':'clicks','type':'counter','params':{'step':1}},{'id':'longs','type':'counter','params':{'step':1}},"
            "{'id':'presses','type':'counter','params':{'step':1}}],"
            "'links':[['b.click','clicks.up'],['b.long','longs.up'],['b.pressed','presses.up']]}",
            t_button );
  harnessLoad( json );
}

static void test_debounce( void ) {

  loadCounters( "plus" );
  harnessButton( BTN_PLUS, true );  // a 10 ms spike is ignored
  harnessRun( 10 );
  harnessButton( BTN_PLUS, false );
  harnessRun( 50 );
  GRAPH_EXPECT( "presses.value", "0" );
  harnessButton( BTN_PLUS, true );
  harnessRun( 10 );
  GRAPH_EXPECT( "b.down", "false" );
  harnessRun( 20 );
  GRAPH_EXPECT( "b.down", "true" );
  GRAPH_EXPECT( "presses.value", "1" );
  TEST_ASSERT_TRUE( buttonDown( BTN_PLUS ) );
}

static void test_click_and_long_press( void ) {

  loadCounters( "trig" );
  harnessButton( BTN_TRIG, true );
  harnessRun( 200 );
  harnessButton( BTN_TRIG, false );
  harnessRun( 50 );
  GRAPH_EXPECT( "clicks.value", "1" );
  GRAPH_EXPECT( "longs.value", "0" );
  harnessButton( BTN_TRIG, true );
  harnessRun( 560 );
  GRAPH_EXPECT( "longs.value", "0" );
  harnessRun( 60 );
  GRAPH_EXPECT( "longs.value", "1" );  // fires while held …
  harnessRun( 1000 );
  GRAPH_EXPECT( "longs.value", "1" );  // … once
  harnessButton( BTN_TRIG, false );
  harnessRun( 50 );
  GRAPH_EXPECT( "clicks.value", "1" );  // no click after a long press
  GRAPH_EXPECT( "presses.value", "2" );
}

static void test_virtual_press_expires( void ) {

  loadCounters( "minus" );
  TEST_ASSERT_EQUAL_STRING( "ok", errName( buttonsVirtual( BTN_MINUS, true ) ) );
  harnessRun( 30 );
  GRAPH_EXPECT( "b.down", "true" );
  for ( int k = 0; k < 5; ++k ) {  // refreshed every 300 ms: stays down

    harnessRun( 300 );
    buttonsVirtual( BTN_MINUS, true );
  }
  GRAPH_EXPECT( "b.down", "true" );
  harnessRun( 1100 );  // not refreshed: released after 1 s
  GRAPH_EXPECT( "b.down", "false" );
  GRAPH_EXPECT( "longs.value", "1" );
  buttonsVirtual( BTN_MINUS, true );
  harnessRun( 100 );
  buttonsVirtualClear();  // link lost
  harnessRun( 30 );
  GRAPH_EXPECT( "b.down", "false" );
  TEST_ASSERT_EQUAL_STRING( "bad_args", errName( buttonsVirtual( BTN_COUNT, true ) ) );
}

static void test_events( void ) {

  event_t e;
  while ( eventsTake( &e ) ) {
  }
  buttonsVirtual( BTN_PLUS, true );
  harnessRun( 30 );
  bool seen = false;
  while ( eventsTake( &e ) ) {

    if ( EVT_BUTTON == e.kind ) {

      TEST_ASSERT_EQUAL_STRING( "plus", e.a );
      TEST_ASSERT_EQUAL_INT32( 1, e.n1 );
      TEST_ASSERT_EQUAL_INT32( 1, e.n2 );  // virtual
      seen = true;
    }
  }
  TEST_ASSERT_TRUE( seen );
  hal_button_t b;
  TEST_ASSERT_TRUE( buttonParse( "trig", &b ) );
  TEST_ASSERT_EQUAL( BTN_TRIG, b );
  TEST_ASSERT_FALSE( buttonParse( "aux", &b ) );
}

static void test_wake_press_counts( void ) {

  halHostBoard()->wake    = HAL_WAKE_BUTTON;  // deep sleep ended by PLUS
  halHostBoard()->wakeBtn = BTN_PLUS;
  simDeviceReboot();
  harnessRun( 100 );
  GRAPH_EXPECT( "speed.value", "60" );  // default configuration: PLUS stepped 30 → 60
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_debounce );
  RUN_TEST( test_click_and_long_press );
  RUN_TEST( test_virtual_press_expires );
  RUN_TEST( test_events );
  RUN_TEST( test_wake_press_counts );
  return UNITY_END();
}
