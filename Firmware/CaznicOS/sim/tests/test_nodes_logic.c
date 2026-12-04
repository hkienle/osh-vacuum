// test_nodes_logic.c – Behaviour of every Logic node type (PLAN §4.5): table-driven input sequences over virtual time.
// Inputs of the node under test ("n") are forced with overrides; each step runs ticks and checks outputs.
#include "graph_env.h"
#include "services/remember.h"
#include "unity.h"

void setUp( void ) { graphEnvSetUp(); }

void tearDown( void ) { graphEnvTearDown(); }

static void test_compare_plain( void ) {

  graphEnvSingle( "compare", "{'op':'>','b':3}" );
  static const node_step_t steps[] = {
    { "a=5", 1, "out=true" },     { "a=3", 1, "out=false" },  { "a=null", 1, "out=null" },
    { "a=1 b=0", 1, "out=true" },  // a linked/forced b replaces the parameter
  };
  GRAPH_RUN( steps );
}

static void test_compare_hysteresis( void ) {

  graphEnvSingle( "compare", "{'op':'<','b':35,'hysteresis':1}" );
  static const node_step_t steps[] = {
    { "a=34", 1, "out=true" },     { "a=35.2", 1, "out=true" },   // stays on inside the band
    { "a=35.6", 1, "out=false" },  { "a=34.8", 1, "out=false" },  // stays off inside the band
    { "a=34.4", 1, "out=true" },
  };
  GRAPH_RUN( steps );
}

static void test_compare_equal( void ) {

  graphEnvSingle( "compare", "{'op':'=','b':10,'hysteresis':0.5}" );
  static const node_step_t eq[] = { { "a=10.4", 1, "out=true" }, { "a=10.6", 1, "out=false" } };
  GRAPH_RUN( eq );
  graphEnvSingle( "compare", "{'op':'!=','b':10}" );
  static const node_step_t ne[] = { { "a=10", 1, "out=false" }, { "a=10.01", 1, "out=true" } };
  GRAPH_RUN( ne );
  graphEnvSingle( "compare", "{'op':'>=','b':10}" );
  static const node_step_t ge[] = { { "a=10", 1, "out=true" }, { "a=9.9", 1, "out=false" } };
  GRAPH_RUN( ge );
}

static void test_logic_ops( void ) {

  graphEnvSingle( "logic", "{'op':'and'}" );
  static const node_step_t andSteps[] = {
    { "", 0, "out=null" },  // nothing connected
    { "a=true b=true", 1, "out=true" },
    { "b=false", 1, "out=false" },
    { "b=null", 1, "out=false" },  // invalid counts as off
  };
  GRAPH_RUN( andSteps );
  graphEnvSingle( "logic", "{'op':'xor'}" );
  static const node_step_t xorSteps[] = { { "a=true b=true c=true", 1, "out=true" }, { "c=false", 1, "out=false" } };
  GRAPH_RUN( xorSteps );
  graphEnvSingle( "logic", "{'op':'nor'}" );
  static const node_step_t norSteps[] = { { "a=false d=false", 1, "out=true" }, { "d=true", 1, "out=false" } };
  GRAPH_RUN( norSteps );
  graphEnvSingle( "logic", "{'op':'nand'}" );
  static const node_step_t nandSteps[] = { { "a=true b=true", 1, "out=false" }, { "b=false", 1, "out=true" } };
  GRAPH_RUN( nandSteps );
  graphEnvSingle( "logic", "{'op':'or'}" );
  static const node_step_t orSteps[] = {
    { "a=false c=false", 1, "out=false" },
    { "c=true", 1, "out=true" },
    { "c=false h=true", 1, "out=true" },  // eight inputs, one collecting input
  };
  GRAPH_RUN( orSteps );
}

static void test_not_and_gate( void ) {

  graphEnvSingle( "not", NULL );
  static const node_step_t notSteps[] = {
    { "", 0, "out=true" },  // unconnected input: default false
    { "in=true", 1, "out=false" },
    { "in=null", 1, "out=null" },
  };
  GRAPH_RUN( notSteps );
  graphEnvSingle( "gate", "{'closed_value':-1}" );
  static const node_step_t gateSteps[] = {
    { "in=5", 1, "out=5" },  // open defaults to true
    { "open=false", 1, "out=-1" },
    { "open=null", 1, "out=-1" },  // invalid open counts as closed
    { "open=true in=null", 1, "out=null" },
  };
  GRAPH_RUN( gateSteps );
}

static void test_select_family( void ) {

  graphEnvSingle( "select", NULL );
  static const node_step_t sel[] = {
    { "", 0, "out=0" },  // condition unconnected: false → b
    { "cond=true", 1, "out=100" },
    { "a=42", 1, "out=42" },
    { "b=null", 1, "out=42" },  // only the selected input must be valid
    { "cond=false", 1, "out=null" },
    { "cond=null", 1, "out=null" },
  };
  GRAPH_RUN( sel );
  graphEnvSingle( "select_color", NULL );
  static const node_step_t col[] = { { "cond=true", 1, "color='#FF5A00'" }, { "cond=false", 1, "color='#000000'" } };
  GRAPH_RUN( col );
  graphEnvSingle( "select_text", "{'b':'AUS'}" );
  static const node_step_t txt[] = { { "cond=true", 1, "text='ON'" }, { "cond=false", 1, "text='AUS'" } };
  GRAPH_RUN( txt );
}

static void test_toggle( void ) {

  graphEnvSingle( "toggle", NULL );
  static const node_step_t steps[] = {
    { "", 0, "state=false" },
    { "trigger=true", 1, "state=true" },
    { "", 3, "state=true" },  // held: one flip only
    { "trigger=false", 1, "state=true" },
    { "trigger=true", 1, "state=false" },
    { "set=true", 1, "state=true" },
    { "reset=true", 1, "state=false" },  // reset wins over set
    { "reset=false set=false trigger=false", 1, "state=false" },
  };
  GRAPH_RUN( steps );
  graphEnvSingle( "toggle", "{'start':true}" );
  static const node_step_t start[] = { { "", 0, "state=true" } };
  GRAPH_RUN( start );
}

static void test_edge( void ) {

  graphEnvSingle( "edge", NULL );
  static const node_step_t steps[] = {
    { "in=true", 1, "rise=true fall=false change=true" },
    { "", 1, "rise=false fall=false change=false" },
    { "in=false", 1, "rise=false fall=true change=true" },
    { "in=null", 1, "change=false" },  // invalid counts as off
  };
  GRAPH_RUN( steps );
}

static void test_counter( void ) {

  graphEnvSingle( "counter", "{'min':0,'max':30,'step':10,'start':10}" );
  static const node_step_t steps[] = {
    { "", 0, "value=10" },
    { "up=true", 1, "value=20" },   { "up=false", 1, "value=20" }, { "up=true", 1, "value=30" },
    { "up=false", 1, "value=30" },  { "up=true", 1, "value=30" },  // clamped at max
    { "down=true", 1, "value=20" }, { "reset=true", 1, "value=10" },
  };
  GRAPH_RUN( steps );
  graphEnvSingle( "counter", "{'min':0,'max':20,'step':10,'wrap':true}" );
  static const node_step_t wrap[] = {
    { "down=true", 1, "value=20" },  // below min wraps to max
    { "down=false up=true", 1, "value=0" },
  };
  GRAPH_RUN( wrap );
}

static void test_levels( void ) {

  graphEnvSingle( "levels", NULL );
  static const node_step_t steps[] = {
    { "", 0, "value=30 index=0" },
    { "up=true", 1, "value=60 index=1" },   { "up=false", 1, "value=60" },
    { "up=true", 1, "value=100 index=2" },  { "up=false", 1, "" },
    { "up=true", 1, "value=100 index=2" },  // stays at the top without wrap
    { "down=true up=false", 1, "value=60" },
    { "reset=true", 1, "value=30 index=0" },
  };
  GRAPH_RUN( steps );
  graphEnvSingle( "levels", "{'levels':[1,2],'start':1,'wrap':true}" );
  static const node_step_t wrap[] = { { "", 0, "value=2" }, { "up=true", 1, "value=1 index=0" } };
  GRAPH_RUN( wrap );
}

static void test_hold_and_fallback( void ) {

  graphEnvSingle( "hold", NULL );
  static const node_step_t hold[] = {
    { "in=5", 1, "out=5" },
    { "hold=true in=7", 3, "out=5" },
    { "hold=false", 1, "out=7" },
    { "in=null", 1, "out=null" },
  };
  GRAPH_RUN( hold );
  graphEnvSingle( "fallback", "{'value':-2}" );
  static const node_step_t fb[] = { { "in=5", 1, "out=5 valid=true" }, { "in=null", 1, "out=-2 valid=false" } };
  GRAPH_RUN( fb );
}

static void test_previous( void ) {

  graphEnvSingle( "previous", "{'start':7}" );
  static const node_step_t steps[] = {
    { "", 0, "out=7" },  // first tick: the start value
    { "in=5", 1, "out=0" },  // the load tick latched the unconnected default 0
    { "", 1, "out=5" },
    { "in=null", 1, "out=5" },
    { "", 1, "out=null" },
  };
  GRAPH_RUN( steps );
}

static void test_if_family( void ) {

  graphEnvSingle( "if_num", "{'count':3,'v1':100,'v2':60,'v3':30,'else':0}" );
  static const node_step_t steps[] = {
    { "", 0, "out=0 which=0" },
    { "c3=true", 1, "out=30 which=3" },
    { "c2=true", 1, "out=60 which=2" },  // the first condition that is on wins
    { "c1=true", 1, "out=100 which=1" },
    { "c1=null", 1, "out=60 which=2" },   // an invalid condition counts as off
    { "v2=null", 1, "out=null which=2" },  // the chosen value is invalid
    { "v3=null c2=false", 1, "out=null which=3" },
    { "c3=false else=null", 1, "out=null which=0" },
    { "else=7", 1, "out=7" },  // a linked value replaces the parameter
  };
  GRAPH_RUN( steps );
  graphEnvSingle( "if_num", "{'count':1}" );
  static const node_step_t one[] = { { "c2=true", 1, "out=0 which=0" }, { "c1=true", 1, "out=100 which=1" } };
  GRAPH_RUN( one );
  graphEnvSingle( "if_color", NULL );
  static const node_step_t col[] = {
    { "", 0, "color='#000000'" }, { "c2=true", 1, "color='#FF5A00'" }, { "c1=true", 1, "color='#FF0000'" } };
  GRAPH_RUN( col );
  graphEnvSingle( "if_text", "{'v2':'LOW BAT'}" );
  static const node_step_t txt[] = { { "", 0, "text='OK'" }, { "c2=true", 1, "text='LOW BAT'" }, { "c1=true", 1, "text='HOT'" } };
  GRAPH_RUN( txt );
}

static void test_choose_family( void ) {

  graphEnvSingle( "choose_num", NULL );  // 0, 30, 60
  static const node_step_t steps[] = {
    { "", 0, "out=0" },  // unconnected number: 0
    { "index=1", 1, "out=30" },
    { "index=1.6", 1, "out=60" },  // rounded
    { "index=7", 1, "out=60" },    // limited to the values in use
    { "index=-3", 1, "out=0" },
    { "index=null", 1, "out=null" },
    { "index=1 v1=null", 1, "out=null" },
    { "index=2", 1, "out=60" },  // only the chosen value must be valid
  };
  GRAPH_RUN( steps );
  graphEnvSingle( "choose_num", "{'count':5,'v4':9}" );
  static const node_step_t five[] = { { "index=4", 1, "out=9" }, { "index=6", 1, "out=9" } };
  GRAPH_RUN( five );
  graphEnvSingle( "choose_color", NULL );
  static const node_step_t col[] = { { "index=1", 1, "color='#FF5A00'" } };
  GRAPH_RUN( col );
  graphEnvSingle( "choose_text", "{'v2':'MAX'}" );
  static const node_step_t txt[] = { { "", 0, "text='ECO'" }, { "index=2", 1, "text='MAX'" } };
  GRAPH_RUN( txt );
}

static void test_in_range( void ) {

  graphEnvSingle( "in_range", NULL );  // 10 … 45
  static const node_step_t steps[] = {
    { "value=20", 1, "in=true" },   { "value=45", 1, "in=true" },  { "value=45.1", 1, "in=false" },
    { "value=10", 1, "in=true" },   { "value=9.9", 1, "in=false" }, { "value=null", 1, "in=null" },
    { "value=20 min=30", 1, "in=false" },
    { "min=50 max=10", 1, "in=true" },  // swapped limits still mean 10 … 50
    { "max=null", 1, "in=null" },
  };
  GRAPH_RUN( steps );
  graphEnvSingle( "in_range", "{'hysteresis':2}" );
  static const node_step_t band[] = {
    { "value=20", 1, "in=true" },
    { "value=9.5", 1, "in=true" },     // on: stays on up to 1 outside
    { "value=8.9", 1, "in=false" },
    { "value=10.5", 1, "in=false" },   // off: needs to be 1 inside
    { "value=11", 1, "in=true" },
    { "value=45.9", 1, "in=true" },    { "value=46.1", 1, "in=false" },
    { "value=44.5", 1, "in=false" },   { "value=44", 1, "in=true" },
  };
  GRAPH_RUN( band );
}

static void test_changed( void ) {

  graphEnvSingle( "changed", NULL );  // step 1
  static const node_step_t steps[] = {
    { "", 0, "changed=true last=0" },  // the first valid value counts as a change
    { "", 1, "changed=false last=0" },
    { "value=0.5", 1, "changed=false last=0" },
    { "value=1", 1, "changed=true last=1" },
    { "", 1, "changed=false last=1" },
    { "value=0.2", 1, "changed=false" },  // less than a step from the last change
    { "value=-0.1", 1, "changed=true last=-0.1" },
    { "value=null", 1, "changed=false last=null" },
    { "value=-0.1", 1, "changed=true last=-0.1" },  // valid again
  };
  GRAPH_RUN( steps );
  graphEnvSingle( "changed", "{'step':0}" );
  static const node_step_t any[] = { { "value=0.01", 1, "changed=true" }, { "", 1, "changed=false" } };
  GRAPH_RUN( any );
}

static void test_start_pulse( void ) {

  graphEnvSingle( "start", NULL );
  static const node_step_t steps[] = { { "", 0, "start=true" }, { "", 1, "start=false" }, { "", 5, "start=false" } };
  GRAPH_RUN( steps );
  // Editing the running configuration gives no pulse; another configuration does.
  graphEnvLoad( "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'n','type':'start'},{'id':'k','type':'const_num'}],'links':[]}" );
  GRAPH_EXPECT( "n.start", "false" );
  graphEnvLoad( "{'caznic':1,'id':'u','name':'U','nodes':[{'id':'n','type':'start'}],'links':[]}" );
  GRAPH_EXPECT( "n.start", "true" );
  graphEnvTicks( 1 );
  GRAPH_EXPECT( "n.start", "false" );
  graphEnvSingle( "device", NULL );  // Device status has the same pulse
  static const node_step_t device[] = { { "", 0, "start=true" }, { "", 1, "start=false" } };
  GRAPH_RUN( device );
}

static void test_remember( void ) {

  graphEnvSingle( "remember", "{'start':2}" );
  static const node_step_t first[] = {
    { "", 0, "out=2" },  // nothing kept yet: the start value
    { "in=5", 1, "out=2" },  // one tick later
    { "", 1, "out=5" },
    { "in=null", 2, "out=5" },  // invalid values are not kept
  };
  GRAPH_RUN( first );
  graphEnvSingle( "remember", "{'start':2}" );  // a restart: the kept value comes back
  static const node_step_t again[] = { { "", 0, "out=5" }, { "", 3, "out=5" } };
  GRAPH_RUN( again );
  // Another configuration keeps its own value, also when the node carries over into it.
  graphEnvLoad( "{'caznic':1,'id':'u','name':'U','nodes':[{'id':'n','type':'remember','params':{'start':7}}],'links':[]}" );
  GRAPH_EXPECT( "n.out", "7" );
  graphEnvSet( "n.in", "9" );
  graphEnvTicks( 2 );
  GRAPH_EXPECT( "n.out", "9" );
  graphEnvSet( "n.in", "null" );
  graphEnvTicks( 1 );
  graphEnvLoad( "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'n','type':'remember'}],'links':[]}" );
  GRAPH_EXPECT( "n.out", "5" );
  float kept = 0;
  TEST_ASSERT_TRUE( rememberGet( "u", "n", &kept ) );
  TEST_ASSERT_EQUAL_FLOAT( 9, kept );
}

static void test_levels_set( void ) {

  graphEnvSingle( "levels", NULL );  // 30, 60, 100
  static const node_step_t steps[] = {
    { "set=2", 1, "index=2 value=100" },
    { "down=true", 1, "index=1" },             // set unchanged: the buttons work
    { "down=false set=2.2", 1, "index=1" },    // the same stage, rounded: no jump
    { "set=0", 1, "index=0 value=30" },
    { "set=9", 1, "index=2" },                 // limited to the list
    { "set=null", 1, "index=2" },
    { "set=2 down=true", 1, "index=2" },       // valid again: a jump, before the buttons
  };
  GRAPH_RUN( steps );
}

// The last speed stage through power-off: Levels stage → Remember → Levels set, a loop without Previous value.
static void test_levels_remember_loop( void ) {

  static const char kLoop[] =
    "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'lv','type':'levels'},{'id':'r','type':'remember'}],"
    "'links':[['lv.index','r.in'],['r.out','lv.set']]}";
  graphEnvSingle( "const_num", NULL );
  graphEnvLoad( kLoop );
  graphEnvSet( "lv.up", "true" );
  graphEnvTicks( 1 );
  graphEnvSet( "lv.up", "false" );
  graphEnvTicks( 1 );
  graphEnvSet( "lv.up", "true" );
  graphEnvTicks( 3 );
  GRAPH_EXPECT( "lv.index", "2" );
  GRAPH_EXPECT( "r.out", "2" );
  graphEnvSingle( "const_num", NULL );  // a restart
  graphEnvLoad( kLoop );
  GRAPH_EXPECT( "lv.index", "2" );
  GRAPH_EXPECT( "lv.value", "100" );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_compare_plain );
  RUN_TEST( test_compare_hysteresis );
  RUN_TEST( test_compare_equal );
  RUN_TEST( test_logic_ops );
  RUN_TEST( test_not_and_gate );
  RUN_TEST( test_select_family );
  RUN_TEST( test_toggle );
  RUN_TEST( test_edge );
  RUN_TEST( test_counter );
  RUN_TEST( test_levels );
  RUN_TEST( test_hold_and_fallback );
  RUN_TEST( test_previous );
  RUN_TEST( test_if_family );
  RUN_TEST( test_choose_family );
  RUN_TEST( test_in_range );
  RUN_TEST( test_changed );
  RUN_TEST( test_start_pulse );
  RUN_TEST( test_remember );
  RUN_TEST( test_levels_set );
  RUN_TEST( test_levels_remember_loop );
  return UNITY_END();
}
