// test_menu.c – The device menu (proposal §3.3): PLUS + MINUS held 2 s opens and closes it on the display; while it is
// open the graph's buttons are released and the outputs inhibited; PLUS / MINUS move, TRIG edits and confirms, a held
// key repeats, a long MINUS goes back; a confirmed value waits for the link task; 20 s without a press close it;
// "menu": false keeps it off and "menu": {"display"} chooses the display.
#include <math.h>
#include <string.h>

#include "driver/drv_node.h"
#include "driver/drv_registry.h"
#include "embedded_assets.h"
#include "graph/menu.h"
#include "graph/runtime.h"
#include "graph_env.h"
#include "hal_host.h"
#include "services/buttons.h"
#include "services/safety.h"
#include "test_env.h"
#include "unity.h"

#define HEAD "{'caznic':1,'id':'t','name':'T',"
#define NODES                                                                                                    \
  "'nodes':[{'id':'c','type':'const_num','params':{'value':5}},{'id':'on','type':'const_bool'},"                 \
  "{'id':'b','type':'button','params':{'button':'plus'}},{'id':'d','type':'drv:ssd1306_128x64'}],'links':[],"   \
  "'settings':[{'node':'c','param':'value','label':'Level'},{'node':'on','param':'value','label':'Light'}]"

void setUp( void ) {

  graphEnvSetUp();
  drvRegistryInit();
  buttonsInit();
  safetyInit();
  safetyBootDone();
  TEST_ASSERT_EQUAL_INT( 0, drvRegistryLoadBundled( g_embeddedDrivers, g_embeddedDriverCount, NULL ) );
}

void tearDown( void ) {

  graphEnvTearDown();
  drvRegistryInit();
}

static void ticks( uint32_t t_n ) {

  for ( uint32_t k = 0; k < t_n; ++k ) {

    buttonsStep();
    runtimeTick();
    halHostAdvanceUs( 10000 );
  }
}

static void hold( hal_button_t t_btn, bool t_down ) { halHostBoard()->buttons[t_btn] = t_down; }

static void click( hal_button_t t_btn ) {

  hold( t_btn, true );
  ticks( 5 );
  hold( t_btn, false );
  ticks( 5 );
}

static void chord( void ) {

  hold( BTN_PLUS, true );
  hold( BTN_MINUS, true );
  ticks( 205 );
  hold( BTN_PLUS, false );
  hold( BTN_MINUS, false );
  ticks( 5 );
}

static const scr_view_t * view( const char * t_node ) {

  static scr_view_t v;
  const graph_t *   g = runtimeGraph();
  int               k = graphFindNode( g, t_node );
  TEST_ASSERT_TRUE( k >= 0 && drvNodeView( &g->nodes[k], &v ) );
  return &v;
}

// Loads a configuration whose displays work: the menu opens only on a display in state ok, which the io task (not run
// here) would set once the device answered.
static void load( const char * t_json ) {

  graphEnvLoad( t_json );
  const graph_t * g = runtimeGraph();
  for ( uint16_t k = 0; k < g->count; ++k ) {

    scr_view_t v;
    if ( drvNodeView( &g->nodes[k], &v ) ) {

      nodeSetState( &g->nodes[k], NODE_OK, NULL );
    }
  }
}

static void test_the_chord_opens_and_closes_the_menu( void ) {

  load( HEAD NODES "}" );
  ticks( 2 );
  TEST_ASSERT_EQUAL_UINT8( SCR_VIEW_SCREEN, view( "d" )->mode );
  hold( BTN_PLUS, true );
  hold( BTN_MINUS, true );
  ticks( 150 );
  TEST_ASSERT_FALSE( menuOpen() );
  TEST_ASSERT_TRUE( graphEnvValue( "b.down" ).b );  // the graph sees PLUS until the menu opens
  ticks( 60 );
  TEST_ASSERT_TRUE( menuOpen() );
  TEST_ASSERT_TRUE( safetyInhibited() );
  TEST_ASSERT_FALSE( safetyOutputsAllowed() );
  ticks( 1 );
  TEST_ASSERT_FALSE( graphEnvValue( "b.down" ).b );  // … and released while the menu has it
  const scr_view_t * v = view( "d" );
  TEST_ASSERT_EQUAL_UINT8( SCR_VIEW_MENU, v->mode );
  TEST_ASSERT_EQUAL_UINT8( 4, v->menu.count );
  TEST_ASSERT_EQUAL_STRING( "Level", v->menu.rows[0].label );
  TEST_ASSERT_EQUAL_STRING( "5", v->menu.rows[0].value );
  TEST_ASSERT_EQUAL_STRING( "Light", v->menu.rows[1].label );
  TEST_ASSERT_EQUAL_STRING( "Off", v->menu.rows[1].value );
  TEST_ASSERT_EQUAL_STRING( "Info", v->menu.rows[2].label );
  TEST_ASSERT_EQUAL_STRING( "Close", v->menu.rows[3].label );
  TEST_ASSERT_EQUAL_UINT8( 0, v->menu.cursor );
  // Keeping the chord held does not close it again; releasing and holding it 2 s does.
  ticks( 300 );
  TEST_ASSERT_TRUE( menuOpen() );
  hold( BTN_PLUS, false );
  hold( BTN_MINUS, false );
  ticks( 5 );
  chord();
  TEST_ASSERT_FALSE( menuOpen() );
  TEST_ASSERT_FALSE( safetyInhibited() );
  TEST_ASSERT_EQUAL_UINT8( SCR_VIEW_SCREEN, view( "d" )->mode );
  // With TRIG held the chord is not the menu's (all three are STOP).
  hold( BTN_TRIG, true );
  chord();
  hold( BTN_TRIG, false );
  ticks( 5 );
  TEST_ASSERT_FALSE( menuOpen() );
}

static void test_keys_edit_a_setting_and_hand_it_to_the_link_task( void ) {

  load( HEAD NODES "}" );
  chord();
  TEST_ASSERT_TRUE( menuOpen() );
  click( BTN_TRIG );  // edit Level
  TEST_ASSERT_TRUE( view( "d" )->menu.editing );
  click( BTN_PLUS );
  TEST_ASSERT_EQUAL_STRING( "6", view( "d" )->menu.rows[0].value );
  hold( BTN_PLUS, true );  // held 0.88 s: one step, then repeated after 0.5 s every 0.15 s (0.5, 0.65, 0.8)
  ticks( 90 );
  hold( BTN_PLUS, false );
  ticks( 2 );
  TEST_ASSERT_EQUAL_STRING( "10", view( "d" )->menu.rows[0].value );
  click( BTN_MINUS );
  TEST_ASSERT_EQUAL_STRING( "9", view( "d" )->menu.rows[0].value );
  menu_set_t set;
  TEST_ASSERT_FALSE( menuTakeSet( &set ) );
  click( BTN_TRIG );  // confirm
  TEST_ASSERT_FALSE( view( "d" )->menu.editing );
  TEST_ASSERT_TRUE( menuTakeSet( &set ) );
  TEST_ASSERT_EQUAL_STRING( "c.value", set.key );
  TEST_ASSERT_EQUAL_UINT8( MENU_SET_NUM, set.kind );
  TEST_ASSERT_EQUAL_FLOAT( 9, set.num );
  TEST_ASSERT_FALSE( menuTakeSet( &set ) );
  // The value shown is the parameter's until the link task applied it.
  TEST_ASSERT_EQUAL_STRING( "5", view( "d" )->menu.rows[0].value );
  // MINUS moves down (on release), PLUS up; on/off flips.
  click( BTN_MINUS );
  TEST_ASSERT_EQUAL_UINT8( 1, view( "d" )->menu.cursor );
  click( BTN_TRIG );
  click( BTN_PLUS );
  TEST_ASSERT_EQUAL_STRING( "On", view( "d" )->menu.rows[1].value );
  click( BTN_TRIG );
  TEST_ASSERT_TRUE( menuTakeSet( &set ) );
  TEST_ASSERT_EQUAL_STRING( "on.value", set.key );
  TEST_ASSERT_EQUAL_UINT8( MENU_SET_BOOL, set.kind );
  TEST_ASSERT_EQUAL_FLOAT( 1, set.num );
  // Info shows the firmware; a long MINUS goes back to the list, another one closes the menu.
  menuSetFirmware( "9.8.7" );
  click( BTN_MINUS );
  click( BTN_TRIG );
  const scr_view_t * v = view( "d" );
  TEST_ASSERT_EQUAL_STRING( "Battery", v->menu.rows[0].label );
  TEST_ASSERT_EQUAL_STRING( "Firmware", v->menu.rows[2].label );
  TEST_ASSERT_EQUAL_STRING( "9.8.7", v->menu.rows[2].value );
  hold( BTN_MINUS, true );
  ticks( 85 );
  hold( BTN_MINUS, false );
  ticks( 5 );
  TEST_ASSERT_TRUE( menuOpen() );
  TEST_ASSERT_EQUAL_STRING( "Info", view( "d" )->menu.rows[view( "d" )->menu.cursor].label );
  hold( BTN_MINUS, true );
  ticks( 85 );
  hold( BTN_MINUS, false );
  ticks( 5 );
  TEST_ASSERT_FALSE( menuOpen() );
}

static void test_close_and_idle( void ) {

  load( HEAD NODES "}" );
  chord();
  click( BTN_MINUS );
  click( BTN_MINUS );
  click( BTN_MINUS );
  TEST_ASSERT_EQUAL_STRING( "Close", view( "d" )->menu.rows[view( "d" )->menu.cursor].label );
  click( BTN_MINUS );  // stays on the last row
  TEST_ASSERT_EQUAL_STRING( "Close", view( "d" )->menu.rows[view( "d" )->menu.cursor].label );
  click( BTN_TRIG );
  TEST_ASSERT_FALSE( menuOpen() );
  chord();
  TEST_ASSERT_TRUE( menuOpen() );
  ticks( kMenuIdleMs / 10 - 20 );
  TEST_ASSERT_TRUE( menuOpen() );
  ticks( 30 );
  TEST_ASSERT_FALSE( menuOpen() );
  // A new graph closes it.
  chord();
  TEST_ASSERT_TRUE( menuOpen() );
  load( HEAD NODES "}" );
  ticks( 1 );
  TEST_ASSERT_FALSE( menuOpen() );
  TEST_ASSERT_FALSE( safetyInhibited() );
}

static void test_the_configuration_turns_it_off_or_chooses_the_display( void ) {

  load( HEAD NODES ",'menu':false}" );
  chord();
  TEST_ASSERT_FALSE( menuOpen() );
  load( HEAD "'nodes':[{'id':'d1','type':'drv:ssd1306_128x64'},{'id':'d2','type':'drv:ssd1306_128x32'}],"
        "'links':[],'menu':{'display':'d2'}}" );
  chord();
  TEST_ASSERT_TRUE( menuOpen() );
  TEST_ASSERT_EQUAL_UINT8( SCR_VIEW_SCREEN, view( "d1" )->mode );
  TEST_ASSERT_EQUAL_UINT8( SCR_VIEW_MENU, view( "d2" )->mode );
  // Without a display there is no menu.
  load( HEAD "'nodes':[{'id':'c','type':'const_num'}],'links':[]}" );
  chord();
  TEST_ASSERT_FALSE( menuOpen() );
}

// The dashboard choice shows its options and steps through them; the slider uses its own range, step and unit.
static void test_controls_show_options_and_their_range( void ) {

  load( HEAD "'nodes':[{'id':'mode','type':'ctl_choice','params':{'value':2}},"
                     "{'id':'bright','type':'ctl_slider','params':{'value':75,'min':10,'max':80,'step':5}},"
                     "{'id':'d','type':'drv:ssd1306_128x64'}],'links':[],"
                     "'settings':[{'node':'mode','param':'value','label':'Mode'},{'node':'bright','param':'value'}]}" );
  chord();
  TEST_ASSERT_TRUE( menuOpen() );
  TEST_ASSERT_EQUAL_STRING( "Turbo", view( "d" )->menu.rows[0].value );
  click( BTN_TRIG );
  click( BTN_PLUS );  // past the last option: the first
  TEST_ASSERT_EQUAL_STRING( "Eco", view( "d" )->menu.rows[0].value );
  click( BTN_PLUS );
  TEST_ASSERT_EQUAL_STRING( "Normal", view( "d" )->menu.rows[0].value );
  click( BTN_TRIG );
  menu_set_t set;
  TEST_ASSERT_TRUE( menuTakeSet( &set ) );
  TEST_ASSERT_EQUAL_STRING( "mode.value", set.key );
  TEST_ASSERT_EQUAL_UINT8( MENU_SET_NUM, set.kind );
  TEST_ASSERT_EQUAL_FLOAT( 1, set.num );
  click( BTN_MINUS );
  TEST_ASSERT_EQUAL_STRING( "Value", view( "d" )->menu.rows[1].label );
  TEST_ASSERT_EQUAL_STRING( "75 %", view( "d" )->menu.rows[1].value );
  click( BTN_TRIG );
  click( BTN_PLUS );
  click( BTN_PLUS );  // limited to the slider's maximum
  TEST_ASSERT_EQUAL_STRING( "80 %", view( "d" )->menu.rows[1].value );
  click( BTN_MINUS );
  click( BTN_TRIG );
  TEST_ASSERT_TRUE( menuTakeSet( &set ) );
  TEST_ASSERT_EQUAL_STRING( "bright.value", set.key );
  TEST_ASSERT_EQUAL_FLOAT( 75, set.num );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_the_chord_opens_and_closes_the_menu );
  RUN_TEST( test_keys_edit_a_setting_and_hand_it_to_the_link_task );
  RUN_TEST( test_close_and_idle );
  RUN_TEST( test_the_configuration_turns_it_off_or_chooses_the_display );
  RUN_TEST( test_controls_show_options_and_their_range );
  return UNITY_END();
}
