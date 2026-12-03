// test_nodes_math.c – Behaviour of every Math node type (PLAN §4.5): table-driven input sequences over virtual time.
#include "graph_env.h"
#include "unity.h"

void setUp( void ) { graphEnvSetUp(); }

void tearDown( void ) { graphEnvTearDown(); }

static void test_map_range( void ) {

  graphEnvSingle( "map_range", "{'in_min':180,'in_max':30,'out_min':0,'out_max':100}" );
  static const node_step_t inverted[] = {
    { "in=180", 1, "out=0" },  { "in=30", 1, "out=100" }, { "in=105", 1, "out=50" },
    { "in=200", 1, "out=0" },  // clamped
    { "in=null", 1, "out=null" },
  };
  GRAPH_RUN( inverted );
  graphEnvSingle( "map_range", "{'clamp':false}" );
  static const node_step_t unclamped[] = { { "in=150", 1, "out=150" }, { "in=-20", 1, "out=-20" } };
  GRAPH_RUN( unclamped );
  graphEnvSingle( "map_range", "{'curve':'ease'}" );
  static const node_step_t ease[] = { { "in=25", 1, "out=15.625" }, { "in=50", 1, "out=50" }, { "in=120", 1, "out=100" } };
  GRAPH_RUN( ease );
  graphEnvSingle( "map_range", "{'curve':'exponential'}" );
  static const node_step_t expo[] = { { "in=0", 1, "out=0" }, { "in=50", 1, "out=11.920" }, { "in=100", 1, "out=100" } };
  GRAPH_RUN( expo );
  graphEnvSingle( "map_range", "{'in_min':5,'in_max':5}" );
  static const node_step_t empty[] = { { "in=5", 1, "out=null" } };
  GRAPH_RUN( empty );
}

static void test_math_ops( void ) {

  static const struct {
    const char * params;
    const char * set;
    const char * expect;
  } cases[] = {
    { "{'op':'add'}", "a=2 b=3", "out=5" },           { "{'op':'subtract'}", "a=2 b=3", "out=-1" },
    { "{'op':'multiply'}", "a=2 b=3", "out=6" },      { "{'op':'divide'}", "a=3 b=2", "out=1.5" },
    { "{'op':'divide'}", "a=3 b=0", "out=null" },     { "{'op':'min'}", "a=2 b=3", "out=2" },
    { "{'op':'max'}", "a=2 b=3", "out=3" },           { "{'op':'average'}", "a=2 b=3", "out=2.5" },
    { "{'op':'power'}", "a=2 b=3", "out=8" },         { "{'op':'modulo'}", "a=-7 b=3", "out=2" },
    { "{'op':'modulo'}", "a=7 b=0", "out=null" },     { "{'op':'abs'}", "a=-4 b=null", "out=4" },
    { "{'op':'add','b':10}", "a=1", "out=11" },       { "{'op':'add'}", "a=null b=1", "out=null" },
    { "{'op':'power'}", "a=-8 b=0.5", "out=null" },  // not a real number
  };
  for ( size_t k = 0; k < sizeof cases / sizeof cases[0]; ++k ) {

    graphEnvSingle( "math", cases[k].params );
    node_step_t step[] = { { cases[k].set, 1, cases[k].expect } };
    graphEnvRun( cases[k].params, step, 1 );
  }
}

static void test_clamp( void ) {

  graphEnvSingle( "clamp", NULL );
  static const node_step_t steps[] = { { "in=150", 1, "out=100" }, { "in=-5", 1, "out=0" }, { "in=null", 1, "out=null" } };
  GRAPH_RUN( steps );
  graphEnvSingle( "clamp", "{'min':100,'max':0}" );  // swapped bounds are put in order
  static const node_step_t swapped[] = { { "in=150", 1, "out=100" } };
  GRAPH_RUN( swapped );
}

static void test_smooth( void ) {

  graphEnvSingle( "smooth", "{'time_ms':90}" );  // alpha = 10 / (90 + 10) = 0.1
  static const node_step_t steps[] = {
    { "", 0, "out=0" },  // the load tick saw the unconnected default 0 as first sample
    { "in=10", 1, "out=1" },
    { "", 1, "out=1.9" },
    { "in=null", 50, "out=1.9" },  // held for 500 ms
    { "", 1, "out=null" },
    { "in=4", 1, "out=4" },  // the first valid sample after a dropout is taken as is
  };
  GRAPH_RUN( steps );
}

static void test_ramp( void ) {

  graphEnvSingle( "ramp", "{'up_per_s':100,'down_per_s':0}" );  // 1 per tick up, no limit down
  static const node_step_t steps[] = {
    { "in=0", 1, "out=0" },
    { "in=10", 5, "out=5" },
    { "", 5, "out=10" },
    { "", 5, "out=10" },
    { "in=null", 1, "out=null" },
    { "in=0", 1, "out=0" },
  };
  GRAPH_RUN( steps );
}

static void test_deadband( void ) {

  graphEnvSingle( "deadband", NULL );
  static const node_step_t steps[] = {
    { "in=10", 1, "out=10" }, { "in=10.9", 1, "out=10" }, { "in=11.5", 1, "out=11.5" }, { "in=null", 1, "out=null" },
  };
  GRAPH_RUN( steps );
}

static void test_accumulate( void ) {

  graphEnvSingle( "accumulate", "{'gain':5,'min':0,'max':100,'start':30}" );
  static const node_step_t steps[] = {
    { "in=0", 1, "value=30" },  // the first sample is the reference
    { "in=2", 1, "value=40" },
    { "in=1", 1, "value=35" },
    { "in=100", 1, "value=100" },  // clamped at max, no dead zone on the way back
    { "in=99", 1, "value=95" },
    { "in=null", 1, "value=95" },
    { "in=50", 1, "value=95" },  // after an invalid sample: new reference, no jump
    { "reset=true", 1, "value=30" },
  };
  GRAPH_RUN( steps );
}

static void test_expression( void ) {

  graphEnvSingle( "expression", "{'expr':'a * 2 + b'}" );
  static const node_step_t steps[] = {
    { "a=3 b=1", 1, "out=7" },
    { "b=null", 1, "out=null" },
    { "b=0 a=-1", 1, "out=-2" },
  };
  GRAPH_RUN( steps );
  graphEnvSingle( "expression", "{'expr':'clamp(a, 0, 10) / c'}" );
  static const node_step_t div[] = { { "a=20 c=4", 1, "out=2.5" }, { "c=0", 1, "out=null" } };
  GRAPH_RUN( div );
  graphEnvSingle( "expression", NULL );  // default "a"
  static const node_step_t def[] = { { "", 0, "out=0" }, { "a=4", 1, "out=4" } };
  GRAPH_RUN( def );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_map_range );
  RUN_TEST( test_math_ops );
  RUN_TEST( test_clamp );
  RUN_TEST( test_smooth );
  RUN_TEST( test_ramp );
  RUN_TEST( test_deadband );
  RUN_TEST( test_accumulate );
  RUN_TEST( test_expression );
  return UNITY_END();
}
