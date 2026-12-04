// test_nodes_color.c – Behaviour of the Color & Text and Constant node types (PLAN §4.5).
#include "graph_env.h"
#include "unity.h"

void setUp( void ) { graphEnvSetUp(); }

void tearDown( void ) { graphEnvTearDown(); }

static void test_gradient( void ) {

  graphEnvSingle( "gradient", NULL );
  static const node_step_t two[] = {
    { "t=0", 1, "color='#00C853'" },  { "t=100", 1, "color='#FF1744'" }, { "t=50", 1, "color='#80704C'" },
    { "t=150", 1, "color='#FF1744'" }, { "t=null", 1, "color=null" },
  };
  GRAPH_RUN( two );
  graphEnvSingle( "gradient", "{'use_mid':true,'mid':'#FFFFFF','from':'#000000','to':'#000000'}" );
  static const node_step_t three[] = { { "t=50", 1, "color='#FFFFFF'" }, { "t=25", 1, "color='#808080'" }, { "t=75", 1, "color='#808080'" } };
  GRAPH_RUN( three );
}

static void test_hsv( void ) {

  graphEnvSingle( "hsv", NULL );
  static const node_step_t steps[] = {
    { "", 0, "color='#FF0000'" },  // defaults: hue 0, saturation 100, value 100
    { "hue=120", 1, "color='#00FF00'" },
    { "hue=240", 1, "color='#0000FF'" },
    { "hue=-120", 1, "color='#0000FF'" },
    { "hue=360", 1, "color='#FF0000'" },
    { "saturation=0", 1, "color='#FFFFFF'" },
    { "saturation=100 value=50", 1, "color='#800000'" },
    { "value=null", 1, "color=null" },
  };
  GRAPH_RUN( steps );
}

static void test_format( void ) {

  graphEnvSingle( "format", "{'template':'{} rpm'}" );
  static const node_step_t steps[] = { { "value=1840", 1, "text='1840 rpm'" }, { "value=null", 1, "text='-- rpm'" } };
  GRAPH_RUN( steps );
  graphEnvSingle( "format", "{'template':'T {} °C / {}','decimals':1}" );
  static const node_step_t two[] = { { "value=23.46", 1, "text='T 23.5 °C / 23.5'" } };
  GRAPH_RUN( two );
  graphEnvSingle( "format", "{'template':'abcdefghijklmnopqrstuvwxyz{}'}" );  // cut at 32 characters
  static const node_step_t cut[] = { { "value=1234567", 1, "text='abcdefghijklmnopqrstuvwxyz123456'" } };
  GRAPH_RUN( cut );
}

static void test_constants( void ) {

  graphEnvSingle( "const_num", "{'value':42.5,'unit':'%'}" );
  static const node_step_t num[] = { { "", 0, "out=42.5" } };
  GRAPH_RUN( num );
  graphEnvSingle( "const_bool", "{'value':true}" );
  static const node_step_t b[] = { { "", 0, "out=true" } };
  GRAPH_RUN( b );
  graphEnvSingle( "const_color", NULL );
  static const node_step_t col[] = { { "", 0, "out='#FF5A00'" } };
  GRAPH_RUN( col );
  graphEnvSingle( "const_text", "{'value':'Hallo °'}" );
  static const node_step_t txt[] = { { "", 0, "out='Hallo °'" } };
  GRAPH_RUN( txt );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_gradient );
  RUN_TEST( test_hsv );
  RUN_TEST( test_format );
  RUN_TEST( test_constants );
  return UNITY_END();
}
