// test_nodes_controls.c – The dashboard controls (proposal §4.2): switch, slider and choice show their setting, the
// button follows its Press input. Set values and the device menu are covered by test_values.c and test_menu.c.
#include "graph_env.h"
#include "unity.h"

void setUp( void ) { graphEnvSetUp(); }

void tearDown( void ) { graphEnvTearDown(); }

static void test_switch_and_slider( void ) {

  graphEnvSingle( "ctl_switch", NULL );
  static const node_step_t off[] = { { "", 0, "on=false" } };
  GRAPH_RUN( off );
  graphEnvSingle( "ctl_switch", "{'value':true}" );
  static const node_step_t on[] = { { "", 0, "on=true" } };
  GRAPH_RUN( on );
  graphEnvSingle( "ctl_slider", NULL );
  static const node_step_t mid[] = { { "", 0, "value=50" } };
  GRAPH_RUN( mid );
  graphEnvSingle( "ctl_slider", "{'value':150,'max':120}" );  // limited to the slider's range
  static const node_step_t top[] = { { "", 0, "value=120" } };
  GRAPH_RUN( top );
}

static void test_choice( void ) {

  graphEnvSingle( "ctl_choice", "{'value':1}" );
  static const node_step_t normal[] = { { "", 0, "index=1 text='Normal'" } };
  GRAPH_RUN( normal );
  graphEnvSingle( "ctl_choice", "{'value':5,'options':' Low ,High'}" );  // trimmed, limited to the options
  static const node_step_t high[] = { { "", 0, "index=1 text='High'" } };
  GRAPH_RUN( high );
  graphEnvSingle( "ctl_choice", "{'value':7,'options':'1,2,3,4,5,6,7,8,9'}" );  // at most eight
  static const node_step_t eight[] = { { "", 0, "index=7 text='8'" } };
  GRAPH_RUN( eight );
  graphEnvSingle( "ctl_choice", "{'options':''}" );
  static const node_step_t none[] = { { "", 0, "index=null text=null" } };
  GRAPH_RUN( none );
}

static void test_button( void ) {

  graphEnvSingle( "ctl_button", NULL );
  static const node_step_t steps[] = {
    { "", 0, "down=false pressed=false" },
    { "press=true", 1, "down=true pressed=true" },
    { "", 2, "down=true pressed=false" },
    { "press=false", 1, "down=false pressed=false" },
    { "press=true", 1, "pressed=true" },
  };
  GRAPH_RUN( steps );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_switch_and_slider );
  RUN_TEST( test_choice );
  RUN_TEST( test_button );
  return UNITY_END();
}
