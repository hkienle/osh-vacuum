// test_nodes_dashboard.c – The dashboard displays: the peak keeps the highest (or lowest) value and starts again on the
// rising edge of Reset or of the dashboard's Reset button. Value and chart only show their inputs (test_proto.c checks
// that telemetry streams them).
#include "graph_env.h"
#include "unity.h"

void setUp( void ) { graphEnvSetUp(); }

void tearDown( void ) { graphEnvTearDown(); }

static void test_peak_keeps_the_highest( void ) {

  graphEnvSingle( "dsp_peak", NULL );
  static const node_step_t steps[] = {
    { "", 0, "peak=null" },
    { "value=3", 1, "peak=3" },
    { "value=12.5", 1, "peak=12.5" },
    { "value=8", 1, "peak=12.5" },
    { "value=null", 1, "peak=12.5" },  // an invalid value keeps the peak
    { "value=4 reset=true", 1, "peak=4" },
    { "value=9", 1, "peak=9" },        // Reset still on: only its rising edge starts again
    { "reset=false value=2", 1, "peak=9" },
    { "press=true", 1, "peak=2" },     // the dashboard's button
    { "press=false value=5", 1, "peak=5" },
  };
  GRAPH_RUN( steps );
}

static void test_peak_lowest( void ) {

  graphEnvSingle( "dsp_peak", "{'mode':'min'}" );
  static const node_step_t steps[] = {
    { "value=20", 1, "peak=20" },
    { "value=18.2", 1, "peak=18.2" },
    { "value=19", 1, "peak=18.2" },
  };
  GRAPH_RUN( steps );
}

static void test_value_and_chart_have_no_outputs( void ) {

  graphEnvSingle( "dsp_value", "{'unit':'A'}" );
  static const node_step_t value[] = { { "value=1.5", 1, "" } };
  GRAPH_RUN( value );
  graphEnvSingle( "dsp_chart", "{'window':60,'scale':'fixed','min':0,'max':25}" );
  static const node_step_t chart[] = { { "a=1 b=2", 1, "" } };
  GRAPH_RUN( chart );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_peak_keeps_the_highest );
  RUN_TEST( test_peak_lowest );
  RUN_TEST( test_value_and_chart_have_no_outputs );
  return UNITY_END();
}
