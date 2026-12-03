// test_nodes_logic.c – Behaviour of every Logic node type (PLAN §4.5): table-driven input sequences over virtual time.
// Inputs of the node under test ("n") are forced with overrides; each step runs ticks and checks outputs.
#include "graph_env.h"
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
  static const node_step_t orSteps[] = { { "a=false c=false", 1, "out=false" }, { "c=true", 1, "out=true" } };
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
  return UNITY_END();
}
