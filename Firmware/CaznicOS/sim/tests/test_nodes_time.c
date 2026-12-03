// test_nodes_time.c – Behaviour of the Time node types (PLAN §4.5): delay, timer pulse, oscillator, over virtual time.
#include "graph_env.h"
#include "unity.h"

void setUp( void ) { graphEnvSetUp(); }

void tearDown( void ) { graphEnvTearDown(); }

static void test_delay( void ) {

  graphEnvSingle( "delay", "{'on_ms':30,'off_ms':50}" );
  static const node_step_t steps[] = {
    { "in=true", 1, "out=false" },   // t = 0
    { "", 2, "out=false" },          // t = 20 ms
    { "", 1, "out=true" },           // t = 30 ms
    { "in=false", 5, "out=true" },   // 0…40 ms off
    { "", 1, "out=false" },          // 50 ms off
    { "in=true", 2, "out=false" },   // a short on phase is ignored
    { "in=false", 10, "out=false" },
    { "in=null", 1, "out=false" },   // invalid counts as off
  };
  GRAPH_RUN( steps );
  graphEnvSingle( "delay", NULL );  // no delays: follows immediately
  static const node_step_t direct[] = { { "in=true", 1, "out=true" }, { "in=false", 1, "out=false" } };
  GRAPH_RUN( direct );
}

static void test_pulse( void ) {

  graphEnvSingle( "pulse", "{'duration_ms':100}" );
  static const node_step_t steps[] = {
    { "trigger=true", 1, "out=true remaining=0.1" },
    { "trigger=false", 8, "out=true remaining=0.02" },
    { "", 1, "out=true remaining=0.01" },
    { "", 1, "out=false remaining=0" },
    { "trigger=true", 1, "out=true" },
    { "trigger=false", 4, "out=true" },
    { "trigger=true", 1, "remaining=0.1" },  // retrigger restarts the time
    { "trigger=false", 9, "out=true" },
    { "", 1, "out=false" },
  };
  GRAPH_RUN( steps );
  graphEnvSingle( "pulse", "{'duration_ms':100,'retrigger':false}" );
  static const node_step_t once[] = {
    { "trigger=true", 1, "out=true" },
    { "trigger=false", 4, "" },
    { "trigger=true", 1, "remaining=0.05" },  // no restart
    { "trigger=false", 5, "out=false" },
  };
  GRAPH_RUN( once );
}

static void test_oscillator_waves( void ) {

  static const struct {
    const char * params;
    const char * at0;
    const char * at25;
    const char * at50;
  } cases[] = {
    { "{'wave':'saw'}", "out=0 square=true", "out=25", "out=50 square=false" },
    { "{'wave':'triangle'}", "out=0", "out=50", "out=100" },
    { "{'wave':'sine'}", "out=0", "out=50", "out=100" },
    { "{'wave':'square','min':10,'max':20}", "out=20", "out=20", "out=10" },
  };
  for ( size_t k = 0; k < sizeof cases / sizeof cases[0]; ++k ) {

    graphEnvSingle( "oscillator", cases[k].params );  // the load tick is t = 0
    node_step_t steps[] = { { "", 0, cases[k].at0 }, { "", 25, cases[k].at25 }, { "", 25, cases[k].at50 } };
    graphEnvRun( cases[k].params, steps, 3 );
  }
}

static void test_oscillator_period( void ) {

  graphEnvSingle( "oscillator", "{'wave':'saw','period_s':0.2}" );
  static const node_step_t steps[] = { { "", 10, "out=50" }, { "", 10, "out=0" }, { "", 5, "out=25" } };
  GRAPH_RUN( steps );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_delay );
  RUN_TEST( test_pulse );
  RUN_TEST( test_oscillator_waves );
  RUN_TEST( test_oscillator_period );
  return UNITY_END();
}
