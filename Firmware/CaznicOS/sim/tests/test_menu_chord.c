// test_menu_chord.c – M25 review fixes around the device menu's chord and the displays: the menu opens only on a
// display that works (else the buttons stay with the graph and Bluetooth's "button" mode keeps the chord); PLUS and
// MINUS fire nothing for the menu; the menu's "Bluetooth visible" row; a Trend of huge numbers, lines far outside
// and menu values wider than the display; the Oscillator after 30 days; the PID's Error output; loops through
// Remember; the `menu_buttons` warning; "menu": true.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "base/json.h"
#include "driver/drv_node.h"
#include "fake_i2c.h"
#include "graph/catalog.h"
#include "graph/menu.h"
#include "graph/runtime.h"
#include "link_env.h"
#include "services/motor.h"
#include "services/safety.h"
#include "services/screens.h"
#include "sim_harness.h"
#include "unity.h"

#define USB  LINK_USB
#define HEAD "{'caznic':1,'id':'t','name':'T',"

void setUp( void ) { harnessSetUp(); }

void tearDown( void ) { harnessTearDown(); }

// ---------------------------------------------------------------- helpers

static char * quoted( const char * t_s ) {

  size_t n   = strlen( t_s );
  char * out = malloc( n + 1 );
  for ( size_t k = 0; k <= n; ++k ) {

    out[k] = '\'' == t_s[k] ? '"' : t_s[k];
  }
  return out;
}

static void control( void ) {

  linkEnvOpen( USB );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'hello','control':true}" ) );
}

static void ok( const char * t_req ) { cJSON_Delete( linkEnvOk( USB, t_req ) ); }

static void activate( const char * t_doc ) {

  char *   text = quoted( t_doc );
  unsigned x    = linkEnvUpload( USB, text, strlen( text ) );
  free( text );
  char req[96];
  snprintf( req, sizeof req, "{'cmd':'cfg.write','x':%u,'activate':true}", x );
  ok( req );
}

static char * values( void ) {

  cJSON * r    = linkEnvOk( USB, "{'cmd':'values.get'}" );
  char *  text = cJSON_PrintUnformatted( cJSON_GetObjectItem( r, "values" ) );
  cJSON_Delete( r );
  return text;
}

static void press( hal_button_t t_btn ) {

  harnessButton( t_btn, true );
  harnessRun( 50 );
  harnessButton( t_btn, false );
  harnessRun( 50 );
}

static void hold( hal_button_t t_btn, uint32_t t_ms ) {

  harnessButton( t_btn, true );
  harnessRun( t_ms );
  harnessButton( t_btn, false );
  harnessRun( 50 );
}

static void holdBoth( uint32_t t_ms ) {

  harnessButton( BTN_PLUS, true );
  harnessButton( BTN_MINUS, true );
  harnessRun( t_ms );
  harnessButton( BTN_PLUS, false );
  harnessButton( BTN_MINUS, false );
  harnessRun( 50 );
}

static void chord( void ) { holdBoth( 2100 ); }

// An OLED that answers on the simulated bus at 0x3D, the SSD1306 driver's first address.
static void plugOled( void ) { harnessReplay( "ssd1306_128x64", 0, -1, 0x3D ); }

static scr_view_t * view( const char * t_node ) {

  static scr_view_t v;
  const graph_t *   g = runtimeGraph();
  int               k = graphFindNode( g, t_node );
  TEST_ASSERT_TRUE( k >= 0 && drvNodeView( &g->nodes[k], &v ) );
  return &v;
}

static void bleMode( const char * t_mode ) {

  char req[80];
  snprintf( req, sizeof req, "{'cmd':'sys.set','ble':{'mode':'%s'}}", t_mode );
  ok( req );
  harnessRun( 20 );
}

// ---------------------------------------------------------------- the menu needs a display that works

// "menu": {"display": "oled"} names a module that is not there: the chord opens nothing, the motor runs on TRIG and
// presses store no set value.
static void test_menu_opens_without_a_display( void ) {

  control();
  activate( "{'caznic':1,'id':'nodisp','name':'N','nodes':["
            "{'id':'trig','type':'button','params':{'button':'trig'}},"
            "{'id':'k','type':'const_num','params':{'value':42}},{'id':'motor','type':'motor'}],"
            "'links':[['trig.down','motor.enable'],['k.out','motor.speed']],"
            "'settings':[{'node':'motor','param':'max_speed'}],'menu':{'display':'oled'}}" );
  harnessRun( 100 );
  chord();
  TEST_ASSERT_FALSE( menuOpen() );
  TEST_ASSERT_FALSE( safetyInhibited() );
  harnessButton( BTN_TRIG, true );
  harnessRun( 1500 );
  TEST_ASSERT_TRUE( graphEnvValue( "trig.down" ).b );
  TEST_ASSERT_NOT_EQUAL( MOTOR_OFF, motorState() );
  harnessButton( BTN_TRIG, false );
  harnessRun( 50 );
  press( BTN_MINUS );
  press( BTN_TRIG );
  char * v = values();
  TEST_ASSERT_EQUAL_STRING( "{}", v );
  cJSON_free( v );
}

// A display without hardware (state missing) does not take the menu.
static void test_menu_opens_on_a_missing_display( void ) {

  harnessLoad( HEAD "'nodes':[{'id':'oled','type':'drv:ssd1306_128x64'},{'id':'motor','type':'motor'}],'links':[],"
                    "'settings':[{'node':'motor','param':'max_speed'}]}" );
  harnessRun( 3000 );
  TEST_ASSERT_EQUAL_INT( NODE_MISSING, harnessNodeState( "oled" ) );
  harnessButton( BTN_PLUS, true );
  harnessButton( BTN_MINUS, true );
  harnessRun( 2100 );
  TEST_ASSERT_FALSE( menuHasChord() );
  TEST_ASSERT_FALSE( menuOpen() );
  TEST_ASSERT_FALSE( safetyInhibited() );
  harnessButton( BTN_PLUS, false );
  harnessButton( BTN_MINUS, false );
  harnessRun( 50 );
}

// The named display does not work: the menu opens on the first one that does. When that one goes away, the menu
// closes and the buttons return to the graph.
static void test_the_menu_falls_back_to_a_working_display_and_closes_without_it( void ) {

  plugOled();
  harnessLoad( HEAD "'nodes':[{'id':'gone','type':'drv:ssd1306_128x64','params':{'addr':'0x3C'}},"
                    "{'id':'oled','type':'drv:ssd1306_128x64'},{'id':'trig','type':'button'}],'links':[],"
                    "'menu':{'display':'gone'}}" );
  harnessRun( 500 );
  TEST_ASSERT_EQUAL_INT( NODE_OK, harnessNodeState( "oled" ) );
  TEST_ASSERT_NOT_EQUAL( NODE_OK, harnessNodeState( "gone" ) );
  chord();
  TEST_ASSERT_TRUE( menuOpen() );
  TEST_ASSERT_EQUAL_UINT8( SCR_VIEW_MENU, view( "oled" )->mode );
  TEST_ASSERT_EQUAL_UINT8( SCR_VIEW_SCREEN, view( "gone" )->mode );
  harnessButton( BTN_TRIG, true );  // the menu's key
  harnessRun( 50 );
  TEST_ASSERT_FALSE( graphEnvValue( "trig.down" ).b );
  harnessButton( BTN_TRIG, false );
  harnessRun( 50 );
  fakeI2cSetPresent( -1, 0x3D, false );  // unplugged
  harnessRun( 2000 );
  TEST_ASSERT_NOT_EQUAL( NODE_OK, harnessNodeState( "oled" ) );
  TEST_ASSERT_FALSE( menuOpen() );
  TEST_ASSERT_FALSE( safetyInhibited() );
  harnessButton( BTN_TRIG, true );
  harnessRun( 50 );
  TEST_ASSERT_TRUE( graphEnvValue( "trig.down" ).b );
  harnessButton( BTN_TRIG, false );
  harnessRun( 50 );
  // A stale name falls back too.
  fakeI2cSetPresent( -1, 0x3D, true );
  harnessLoad( HEAD "'nodes':[{'id':'oled','type':'drv:ssd1306_128x64'}],'links':[],'menu':{'display':'old'}}" );
  harnessRun( 2000 );
  TEST_ASSERT_EQUAL_INT( NODE_OK, harnessNodeState( "oled" ) );
  chord();
  TEST_ASSERT_TRUE( menuOpen() );
  TEST_ASSERT_EQUAL_UINT8( SCR_VIEW_MENU, view( "oled" )->mode );
}

// ---------------------------------------------------------------- PLUS and MINUS fire nothing for the menu

#define COUNTERS                                                                                                       \
  "{'id':'pp','type':'counter'},{'id':'pc','type':'counter'},{'id':'pl','type':'counter'},"                            \
  "{'id':'pr','type':'counter'},{'id':'mc','type':'counter'},{'id':'ml','type':'counter'},"                            \
  "{'id':'mr','type':'counter'}"
#define COUNTER_LINKS                                                                                                  \
  "['plus.pressed','pp.up'],['plus.click','pc.up'],['plus.long','pl.up'],['plus.released','pr.up'],"                 \
  "['minus.click','mc.up'],['minus.long','ml.up'],['minus.released','mr.up']"

static void expectCounts( const char * t_pp, const char * t_pc, const char * t_pl, const char * t_pr, const char * t_mc,
                          const char * t_ml, const char * t_mr ) {

  GRAPH_EXPECT( "pp.value", t_pp );
  GRAPH_EXPECT( "pc.value", t_pc );
  GRAPH_EXPECT( "pl.value", t_pl );
  GRAPH_EXPECT( "pr.value", t_pr );
  GRAPH_EXPECT( "mc.value", t_mc );
  GRAPH_EXPECT( "ml.value", t_ml );
  GRAPH_EXPECT( "mr.value", t_mr );
}

// With a long-press time of 2 s (PLUS) and the default 0.6 s (MINUS), the chord that opens the menu fires only
// `pressed`: `long` waits, and the press the menu takes over ends without `click`, `long` or `released`.
static void test_chord_clicks_with_long_ms_2000( void ) {

  plugOled();
  harnessLoad( HEAD "'nodes':[{'id':'plus','type':'button','params':{'button':'plus','long_ms':2000}},"
                    "{'id':'minus','type':'button','params':{'button':'minus'}},"
                    "{'id':'oled','type':'drv:ssd1306_128x64'}," COUNTERS "],'links':[" COUNTER_LINKS "]}" );
  harnessRun( 500 );
  harnessButton( BTN_PLUS, true );
  harnessButton( BTN_MINUS, true );
  harnessRun( 1000 );
  TEST_ASSERT_TRUE( menuHasChord() );
  harnessRun( 1100 );
  TEST_ASSERT_TRUE( menuOpen() );
  expectCounts( "10", "0", "0", "0", "0", "0", "0" );
  harnessButton( BTN_PLUS, false );
  harnessButton( BTN_MINUS, false );
  harnessRun( 50 );
  expectCounts( "10", "0", "0", "0", "0", "0", "0" );
  chord();  // closes it: the buttons are the menu's until all are let go
  TEST_ASSERT_FALSE( menuOpen() );
  expectCounts( "10", "0", "0", "0", "0", "0", "0" );
  // Afterwards the buttons work as before.
  press( BTN_PLUS );
  hold( BTN_MINUS, 800 );
  expectCounts( "20", "10", "0", "10", "0", "10", "10" );
  // A chord given up after the long-press time: no `long`, no `click`; the release is the graph's.
  holdBoth( 1000 );
  TEST_ASSERT_FALSE( menuOpen() );
  GRAPH_EXPECT( "ml.value", "10" );
  GRAPH_EXPECT( "mc.value", "0" );
  GRAPH_EXPECT( "mr.value", "20" );
}

// Without a display the chord is not the menu's: PLUS and MINUS behave as single buttons.
static void test_without_a_display_long_fires_during_the_chord( void ) {

  harnessLoad( HEAD "'nodes':[{'id':'plus','type':'button','params':{'button':'plus'}},"
                    "{'id':'minus','type':'button','params':{'button':'minus'}}," COUNTERS "],"
                    "'links':[" COUNTER_LINKS "]}" );
  harnessRun( 100 );
  harnessButton( BTN_PLUS, true );
  harnessButton( BTN_MINUS, true );
  harnessRun( 1000 );
  TEST_ASSERT_FALSE( menuHasChord() );
  GRAPH_EXPECT( "pl.value", "10" );
  GRAPH_EXPECT( "ml.value", "10" );
  harnessButton( BTN_PLUS, false );
  harnessButton( BTN_MINUS, false );
  harnessRun( 50 );
  GRAPH_EXPECT( "pr.value", "10" );
}

// ---------------------------------------------------------------- Bluetooth "button" mode and the menu

// With a display the chord opens the menu and does not make the device visible; the menu's "Bluetooth visible" row
// does, for two minutes. Without a display (or with the menu off) the chord makes it visible as before.
static void test_the_chord_does_one_thing( void ) {

  control();
  bleMode( "button" );
  plugOled();
  harnessLoad( HEAD "'nodes':[{'id':'oled','type':'drv:ssd1306_128x64'}],'links':[]}" );
  harnessRun( 500 );
  TEST_ASSERT_EQUAL( HAL_BLE_HIDDEN, halHostBoard()->ble );
  chord();
  TEST_ASSERT_TRUE( menuOpen() );
  TEST_ASSERT_EQUAL( HAL_BLE_HIDDEN, halHostBoard()->ble );
  scr_view_t * v = view( "oled" );
  TEST_ASSERT_EQUAL_UINT8( 3, v->menu.count );
  TEST_ASSERT_EQUAL_STRING( "Bluetooth visible", v->menu.rows[0].label );
  TEST_ASSERT_EQUAL_STRING( "Off", v->menu.rows[0].value );
  TEST_ASSERT_EQUAL_STRING( "Info", v->menu.rows[1].label );
  press( BTN_TRIG );
  TEST_ASSERT_EQUAL( HAL_BLE_VISIBLE, halHostBoard()->ble );
  TEST_ASSERT_EQUAL_STRING( "On", view( "oled" )->menu.rows[0].value );
  TEST_ASSERT_TRUE( menuOpen() );
  harnessRun( 121000 );  // the menu closed after 20 s; the window lasts two minutes
  TEST_ASSERT_FALSE( menuOpen() );
  TEST_ASSERT_EQUAL( HAL_BLE_HIDDEN, halHostBoard()->ble );
  // "menu": false: the chord is Bluetooth's again.
  harnessLoad( HEAD "'nodes':[{'id':'oled','type':'drv:ssd1306_128x64'}],'links':[],'menu':false}" );
  harnessRun( 100 );
  chord();
  TEST_ASSERT_FALSE( menuOpen() );
  TEST_ASSERT_EQUAL( HAL_BLE_VISIBLE, halHostBoard()->ble );
  // Without the "button" mode the menu has no Bluetooth row.
  bleMode( "always" );
  harnessLoad( HEAD "'nodes':[{'id':'oled','type':'drv:ssd1306_128x64'}],'links':[]}" );
  harnessRun( 100 );
  chord();
  TEST_ASSERT_TRUE( menuOpen() );
  TEST_ASSERT_EQUAL_UINT8( 2, view( "oled" )->menu.count );
  TEST_ASSERT_EQUAL_STRING( "Info", view( "oled" )->menu.rows[0].label );
}

static void test_without_a_display_the_chord_makes_the_device_visible( void ) {

  control();
  bleMode( "button" );
  harnessLoad( HEAD "'nodes':[{'id':'oled','type':'drv:ssd1306_128x64'}],'links':[]}" );  // nothing on the bus
  harnessRun( 500 );
  TEST_ASSERT_EQUAL( HAL_BLE_HIDDEN, halHostBoard()->ble );
  chord();
  TEST_ASSERT_FALSE( menuOpen() );
  TEST_ASSERT_EQUAL( HAL_BLE_VISIBLE, halHostBoard()->ble );
}

// ---------------------------------------------------------------- drawing

static void render( uint8_t * t_buf, const scr_view_t * t_v ) {

  gfx_fb_t fb = { t_buf, 128, 64 };
  scrRender( &fb, t_v );
}

static scr_view_t * trendView( const float * t_samples, uint8_t t_count ) {

  static scr_view_t v;
  memset( &v, 0, sizeof v );
  v.on          = true;
  v.mode        = SCR_VIEW_SCREEN;
  v.screen.type = SCR_TREND;
  v.screen.bar  = NAN;
  v.screen.decimals = -1;
  v.screen.trendCount = t_count;
  memcpy( v.screen.trend, t_samples, t_count * sizeof t_samples[0] );
  return &v;
}

// A Trend of a number beyond the float range: the sample is no value (not infinity), and the renderer skips
// non-finite samples and a range it cannot scale.
static void test_trend_takes_infinity( void ) {

  harnessLoad( HEAD "'nodes':[{'id':'txt','type':'const_text','params':{'value':'1e38'}},"
                    "{'id':'oled','type':'drv:ssd1306_128x64','params':{'screen1':'trend'}}],"
                    "'links':[['txt.out','oled.line1']]}" );
  harnessRun( 3000 );
  scr_view_t * v = view( "oled" );
  TEST_ASSERT_TRUE( v->screen.trendCount > 0 );
  TEST_ASSERT_TRUE( isnan( v->screen.trend[0] ) );
  static uint8_t a[128 * 8], b[128 * 8];
  const float withInf[] = { 1, 2, INFINITY, 3 }, withNan[] = { 1, 2, NAN, 3 };
  render( a, trendView( withInf, 4 ) );
  render( b, trendView( withNan, 4 ) );
  TEST_ASSERT_EQUAL_MEMORY( b, a, sizeof a );
  const float wide[] = { -3e38f, 3e38f, 0 };  // the range overflows to infinity
  render( a, trendView( wide, 3 ) );
  render( b, trendView( wide, 0 ) );
  TEST_ASSERT_EQUAL_MEMORY( b, a, sizeof a );
}

// A line far outside the framebuffer is clipped before it is drawn, so it costs no more than one across it.
static void test_a_line_far_outside_is_clipped( void ) {

  static uint8_t buf[128 * 8];
  gfx_fb_t       fb = { buf, 128, 64 };
  gfxClear( &fb );
  clock_t t0 = clock();
  gfxLine( &fb, 0, 0, 2147483647, 2147483647, true );
  gfxLine( &fb, -500000000, 10, 500000000, 10, true );
  gfxLine( &fb, -5, -5, -1000000, 500000000, true );  // nothing of it is on the display
  double secs = (double)( clock() - t0 ) / CLOCKS_PER_SEC;
  TEST_ASSERT_TRUE_MESSAGE( secs < 0.1, "drawing took longer than a line across the display" );
  int on = 0;
  for ( int y = 0; y < 64; ++y ) {

    for ( int x = 0; x < 128; ++x ) {

      bool want = x == y || 10 == y;
      TEST_ASSERT_EQUAL_MESSAGE( want, gfxGetPixel( &fb, x, y ), "pixel" );
      on += want;
    }
  }
  TEST_ASSERT_EQUAL_INT( 128 + 63, on );
  // A line inside is drawn as before.
  gfxClear( &fb );
  gfxLine( &fb, 3, 4, 9, 1, true );
  TEST_ASSERT_TRUE( gfxGetPixel( &fb, 3, 4 ) );
  TEST_ASSERT_TRUE( gfxGetPixel( &fb, 9, 1 ) );
}

// A menu value wider than the display leaves no room for the label: the label is not drawn (no size_t underflow).
static void test_a_menu_value_wider_than_the_display( void ) {

  static scr_view_t v;
  memset( &v, 0, sizeof v );
  v.on         = true;
  v.mode       = SCR_VIEW_MENU;
  v.menu.count = 2;
  v.menu.cursor = 1;
  strcpy( v.menu.rows[0].label, "Level" );
  memset( v.menu.rows[0].value, 'x', kTextMax );  // 32 characters: 191 pixels
  strcpy( v.menu.rows[1].label, "Close" );
  static uint8_t a[128 * 8], b[128 * 8];
  render( a, &v );
  v.menu.rows[0].label[0] = '\0';
  render( b, &v );
  TEST_ASSERT_EQUAL_MEMORY( b, a, sizeof a );
}

// ---------------------------------------------------------------- nodes

// After 30 days the Oscillator's phase still moves in 10 ms steps (a float of the elapsed milliseconds would not).
static void test_the_oscillator_after_30_days( void ) {

  harnessLoad( HEAD "'nodes':[{'id':'n','type':'oscillator','params':{'wave':'saw','period_s':1,'max':1000}}],"
                    "'links':[]}" );
  const graph_t * g     = runtimeGraph();
  node_ctx_t *    n     = &g->nodes[graphFindNode( g, "n" )];
  uint32_t        saved = n->tick;
  n->type->tick( n );
  float now = n->out[0].num;  // the milliseconds into the period now (saw 0…1000)
  for ( uint32_t ms = 0; ms < 100; ms += 10 ) {

    n->tick = saved + ( 30u * 86400000u + ms ) / 10u;  // 30 days are whole periods
    n->type->tick( n );
    TEST_ASSERT_FLOAT_WITHIN( 1e-2, fmodf( now + (float)ms, 1000.0f ), n->out[0].num );
  }
  n->tick = saved;
}

// The Error output is setpoint − measurement, also with Reverse, and the module's info says so.
static void test_pid_error_reverse( void ) {

  harnessLoad( HEAD "'nodes':[{'id':'m','type':'const_num','params':{'value':4}},"
                    "{'id':'n','type':'pid','params':{'reverse':true,'setpoint':10}}],'links':[['m.out','n.measured']]}" );
  harnessRun( 20 );
  GRAPH_EXPECT( "n.error", "6" );
  const char * info = jsonStr( catalogFind( "pid" )->json, "info", "" );
  TEST_ASSERT_NOT_NULL( strstr( info, "The Error output is always setpoint − measurement" ) );
  TEST_ASSERT_NULL( strstr( info, "Reverse: measurement − setpoint" ) );
}

// ---------------------------------------------------------------- validation

static const problem_t * findProblem( const problems_t * t_list, const char * t_rule ) {

  for ( int k = 0; k < t_list->count; ++k ) {

    if ( 0 == strcmp( t_list->items[k].rule, t_rule ) ) {

      return &t_list->items[k];
    }
  }
  return NULL;
}

// A loop may close through Remember as through Previous value; the error names both.
static void test_remember_breaks_loops( void ) {

  const problems_t * p = graphEnvValidate( HEAD "'nodes':[{'id':'a','type':'math'},{'id':'b','type':'math'}],"
                                                "'links':[['a.out','b.a'],['b.out','a.a']]}" );
  const problem_t * cycle = findProblem( p, "cycle" );
  TEST_ASSERT_NOT_NULL( cycle );
  TEST_ASSERT_EQUAL_STRING( "Feedback loop without a \"Previous value\" or \"Remember\" module", cycle->msg );
  p = graphEnvValidate( HEAD "'nodes':[{'id':'a','type':'math'},{'id':'r','type':'remember'}],"
                             "'links':[['a.out','r.in'],['r.out','a.a']]}" );
  TEST_ASSERT_NULL( findProblem( p, "cycle" ) );
}

// `pressed` and `down` of PLUS or MINUS react to the chord: warned, with the port. `click`, `long` and `released` not.
static void test_menu_buttons_warns_for_pressed_and_down( void ) {

#define BUTTONS HEAD "'nodes':[{'id':'p','type':'button','params':{'button':'plus'}},{'id':'c','type':'counter'}," \
                     "{'id':'d','type':'drv:ssd1306_128x64'}],'links':[['p."
  const problems_t * p = graphEnvValidate( BUTTONS "down','c.up']]}" );
  const problem_t *  w = findProblem( p, "menu_buttons" );
  TEST_ASSERT_NOT_NULL( w );
  TEST_ASSERT_EQUAL_STRING( "p", w->node );
  TEST_ASSERT_EQUAL_STRING( "\"p.down\" also reacts to PLUS + MINUS held for the device menu: use \"click\" or \"long\"",
                            w->msg );
  p = graphEnvValidate( BUTTONS "pressed','c.up']]}" );
  TEST_ASSERT_EQUAL_STRING( "\"p.pressed\" also reacts to PLUS + MINUS held for the device menu: use \"click\" or \"long\"",
                            findProblem( p, "menu_buttons" )->msg );
  TEST_ASSERT_NULL( findProblem( graphEnvValidate( BUTTONS "long','c.up']]}" ), "menu_buttons" ) );
  TEST_ASSERT_NULL( findProblem( graphEnvValidate( BUTTONS "released','c.up']]}" ), "menu_buttons" ) );
  TEST_ASSERT_NULL( findProblem( graphEnvValidate( BUTTONS "click','c.up']]}" ), "menu_buttons" ) );
#undef BUTTONS
}

// "menu" is false, an object or absent; true is a format error, as the documentation and the app say.
static void test_menu_true_is_a_format_error( void ) {

  const problems_t * p = graphEnvValidate( HEAD "'nodes':[],'links':[],'menu':true}" );
  TEST_ASSERT_NOT_NULL( findProblem( p, "format" ) );
  TEST_ASSERT_NULL( findProblem( graphEnvValidate( HEAD "'nodes':[],'links':[],'menu':false}" ), "format" ) );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_menu_opens_without_a_display );
  RUN_TEST( test_menu_opens_on_a_missing_display );
  RUN_TEST( test_the_menu_falls_back_to_a_working_display_and_closes_without_it );
  RUN_TEST( test_chord_clicks_with_long_ms_2000 );
  RUN_TEST( test_without_a_display_long_fires_during_the_chord );
  RUN_TEST( test_the_chord_does_one_thing );
  RUN_TEST( test_without_a_display_the_chord_makes_the_device_visible );
  RUN_TEST( test_trend_takes_infinity );
  RUN_TEST( test_a_line_far_outside_is_clipped );
  RUN_TEST( test_a_menu_value_wider_than_the_display );
  RUN_TEST( test_the_oscillator_after_30_days );
  RUN_TEST( test_pid_error_reverse );
  RUN_TEST( test_remember_breaks_loops );
  RUN_TEST( test_menu_buttons_warns_for_pressed_and_down );
  RUN_TEST( test_menu_true_is_a_format_error );
  return UNITY_END();
}
