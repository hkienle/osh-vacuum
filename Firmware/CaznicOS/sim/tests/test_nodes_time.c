// test_nodes_time.c – Behaviour of the Time node types (PLAN §4.5): delay, timer pulse, oscillator, over virtual time.
#include "graph_env.h"
#include "services/remember.h"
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

static void test_timer( void ) {

  graphEnvSingle( "timer", NULL );
  static const node_step_t steps[] = {
    { "", 0, "run_s=0 total_s=0 running=false" },
    { "run=true", 100, "run_s=1 total_s=1 running=true" },
    { "run=false", 50, "run_s=1 total_s=1 running=false" },  // this run is held after it stops
    { "run=true", 50, "run_s=0.5 total_s=1.5" },             // a new run starts from 0
    { "reset=true", 1, "run_s=0.01 total_s=0.01" },          // reset: both from 0
    { "reset=false", 1, "run_s=0.02 total_s=0.02" },
    { "run=null", 1, "running=false" },                      // invalid counts as off
  };
  GRAPH_RUN( steps );
}

// Keep: the total survives a restart. It is kept every full minute, when a run stops and on reset.
static void test_timer_keeps_the_total( void ) {

  graphEnvSingle( "timer", NULL );
  graphEnvSet( "n.run", "true" );
  graphEnvTicks( 6050 );  // 60.5 s: kept at 60 s
  float kept = 0;
  TEST_ASSERT_TRUE( rememberGet( "t", "n", &kept ) );
  TEST_ASSERT_EQUAL_FLOAT( 60, kept );  // what a power cut now would leave
  graphEnvSingle( "timer", NULL );  // a restart while it ran: the node stops, which keeps the half minute too
  GRAPH_EXPECT( "n.total_s", "60.5" );
  GRAPH_EXPECT( "n.run_s", "0" );
  graphEnvSet( "n.run", "true" );
  graphEnvTicks( 150 );
  graphEnvSet( "n.run", "false" );
  graphEnvTicks( 1 );  // the stop keeps it
  graphEnvSingle( "timer", NULL );
  GRAPH_EXPECT( "n.total_s", "62" );
  graphEnvSet( "n.reset", "true" );
  graphEnvTicks( 1 );
  graphEnvSingle( "timer", NULL );
  GRAPH_EXPECT( "n.total_s", "0" );
  graphEnvSet( "n.run", "true" );
  graphEnvTicks( 100 );
  graphEnvSet( "n.run", "false" );
  graphEnvTicks( 1 );
  graphEnvSingle( "timer", "{'keep':false}" );  // without Keep it starts from 0
  GRAPH_EXPECT( "n.total_s", "0" );
}

static void test_sequence( void ) {

  graphEnvSingle( "sequence", "{'v1':100,'t1':0.05,'v2':50,'t2':0.1,'idle':-1}" );
  static const node_step_t steps[] = {
    { "", 0, "value=-1 running=false step=0" },
    { "start=true", 1, "value=100 running=true step=1 done=false" },
    { "", 4, "value=100 step=1" },
    { "", 1, "value=50 step=2" },  // 50 ms after the start
    { "", 9, "value=50 step=2" },
    { "", 1, "value=-1 running=false step=0 done=true" },
    { "", 1, "done=false" },
    { "start=false", 1, "running=false" },
    { "start=true", 3, "step=1" },
    { "", 2, "step=1" },
    { "start=false", 1, "step=2" },
    { "start=true", 1, "step=1 value=100" },  // a new start begins again at step 1
    { "stop=true", 1, "value=-1 running=false done=false" },
    { "stop=false start=false", 5, "running=false" },
  };
  GRAPH_RUN( steps );
  graphEnvSingle( "sequence", "{'count':1,'t1':0.02,'loop':true}" );
  static const node_step_t loop[] = {
    { "start=true", 1, "step=1 value=100" },
    { "", 2, "step=1 running=true done=false" },  // the last step is followed by the first
    { "", 20, "running=true done=false" },
  };
  GRAPH_RUN( loop );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_delay );
  RUN_TEST( test_pulse );
  RUN_TEST( test_oscillator_waves );
  RUN_TEST( test_oscillator_period );
  RUN_TEST( test_timer );
  RUN_TEST( test_timer_keeps_the_total );
  RUN_TEST( test_sequence );
  return UNITY_END();
}
