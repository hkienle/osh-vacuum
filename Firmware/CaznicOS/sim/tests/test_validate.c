// test_validate.c – Validation rules of PLAN §4.6: the shared parity corpus (sim/tests/corpus, also run by the app's
// validator) and focused checks of resources, I2C rules, driver limits and warnings with small test node types.
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/json.h"
#include "base/mem.h"
#include "driver/drv_registry.h"
#include "embedded_assets.h"
#include "graph/catalog.h"
#include "graph/config.h"
#include "graph/validate.h"
#include "graph_env.h"
#include "test_env.h"
#include "unity.h"

enum { kCorpusMin = 26, kCorpusCap = 256, kCap = 64 };

void setUp( void ) { graphEnvSetUp(); }

void tearDown( void ) { graphEnvTearDown(); }

// ---------------------------------------------------------------- helpers

static bool hasProblem( const problems_t * t_list, severity_t t_sev, const char * t_rule ) {

  for ( uint16_t k = 0; k < t_list->count; ++k ) {

    if ( t_list->items[k].severity == t_sev && 0 == strcmp( t_list->items[k].rule, t_rule ) ) {

      return true;
    }
  }
  return false;
}

static bool listed( const cJSON * t_rules, const char * t_rule ) {

  const cJSON * it;
  cJSON_ArrayForEach( it, t_rules ) {

    if ( cJSON_IsString( it ) && 0 == strcmp( it->valuestring, t_rule ) ) {

      return true;
    }
  }
  return false;
}

// "fan_in(m) resource(b2) …": every problem of a list, for failure messages.
static const char * describeProblems( const problems_t * t_list ) {

  static char out[512];
  size_t      len = 0;
  out[0]          = 0;
  for ( uint16_t k = 0; k < t_list->count && len < sizeof out - 64; ++k ) {

    const problem_t * p = &t_list->items[k];
    len += (size_t)snprintf( out + len, sizeof out - len, "%s%s(%s: %.30s) ", p->severity ? "~" : "", p->rule, p->node,
                             p->msg );
  }
  return out;
}

static const problem_t * findProblem( const problems_t * t_list, const char * t_rule ) {

  for ( uint16_t k = 0; k < t_list->count; ++k ) {

    if ( 0 == strcmp( t_list->items[k].rule, t_rule ) ) {

      return &t_list->items[k];
    }
  }
  return NULL;
}

// ---------------------------------------------------------------- corpus

// Checks one corpus file: the set of error rules must match `_expect.errors` exactly, and every rule in
// `_expect.warnings` must be reported (more warnings are allowed).
static void checkCorpusFile( const char * t_name ) {

  char path[128];
  snprintf( path, sizeof path, "sim/tests/corpus/%s", t_name );
  size_t        len;
  char *        text   = testReadFile( path, &len );
  cJSON *       doc    = jsonParse( text, len );
  const cJSON * expect = cJSON_GetObjectItemCaseSensitive( doc, "_expect" );
  TEST_ASSERT_NOT_NULL_MESSAGE( expect, t_name );
  const cJSON * errors   = cJSON_GetObjectItemCaseSensitive( expect, "errors" );
  const cJSON * warnings = cJSON_GetObjectItemCaseSensitive( expect, "warnings" );
  static problem_t items[kCorpusCap];  // room for a warning per node of the oversized documents
  problems_t       list;
  problemsInit( &list, items, kCorpusCap );
  config_t * cfg = configParse( text, len, &list );
  if ( cfg ) {

    validateConfig( cfg, &list );
  }
  char msg[700];
  snprintf( msg, sizeof msg, "%s: %s", t_name, describeProblems( &list ) );
  const cJSON * it;
  cJSON_ArrayForEach( it, errors ) { TEST_ASSERT_TRUE_MESSAGE( hasProblem( &list, SEV_ERROR, it->valuestring ), msg ); }
  cJSON_ArrayForEach( it, warnings ) { TEST_ASSERT_TRUE_MESSAGE( hasProblem( &list, SEV_WARNING, it->valuestring ), msg ); }
  for ( uint16_t k = 0; k < list.count; ++k ) {

    TEST_ASSERT_TRUE_MESSAGE( SEV_WARNING == items[k].severity || listed( errors, items[k].rule ), msg );
  }
  configFree( cfg );
  cJSON_Delete( doc );
  memFree( text );
}

static int compareNames( const void * t_a, const void * t_b ) {

  return strcmp( *(const char * const *)t_a, *(const char * const *)t_b );
}

static void test_corpus( void ) {

  DIR * dir = opendir( CAZNIC_ROOT "/sim/tests/corpus" );
  TEST_ASSERT_NOT_NULL( dir );
  char *          names[128];
  int             count = 0;
  struct dirent * ent;
  while ( ( ent = readdir( dir ) ) && count < 128 ) {

    size_t n = strlen( ent->d_name );
    if ( n > 5 && 0 == strcmp( ent->d_name + n - 5, ".json" ) ) {

      names[count++] = strdup( ent->d_name );
    }
  }
  closedir( dir );
  qsort( names, (size_t)count, sizeof names[0], compareNames );
  for ( int k = 0; k < count; ++k ) {

    checkCorpusFile( names[k] );
    free( names[k] );
  }
  TEST_ASSERT_GREATER_OR_EQUAL_INT( kCorpusMin, count );
}

// ---------------------------------------------------------------- test node types

static void noTick( node_ctx_t * t_n ) { (void)t_n; }

static const char kButtonDesc[] = CZ_JSON( {
  "name": "Test button",
  "category": "input",
  "summary": "Claims one button",
  "outputs": [ { "id": "pressed", "name": "Pressed", "type": "bool" } ],
  "params": [ { "id": "button", "name": "Button", "type": "enum", "rebuild": true,
                "options": [ { "v": "trig", "label": "TRIG" }, { "v": "aux", "label": "AUX" } ] } ],
  "resources": [ "btn:{button}" ]
} );

static const char kLedDesc[] = CZ_JSON( {
  "name": "Test strip",
  "category": "output",
  "summary": "Claims a pixel range",
  "inputs": [ { "id": "color", "name": "Color", "type": "color" } ],
  "params": [ { "id": "first", "name": "First", "type": "num", "default": 0, "min": 0, "max": 255, "rebuild": true },
              { "id": "count", "name": "Count", "type": "num", "default": 10, "min": 1, "max": 256, "rebuild": true } ],
  "resources": [ "led:{first}+{count}" ]
} );

static const char kI2cDesc[] = CZ_JSON( {
  "name": "Test sensor",
  "category": "device",
  "summary": "Claims an I2C address",
  "outputs": [ { "id": "value", "name": "Value", "type": "num" } ],
  "params": [ { "id": "addr", "name": "Address", "type": "addr", "rebuild": true,
                "options": [ { "v": "0x44", "label": "0x44" }, { "v": "0x45", "label": "0x45" },
                             { "v": "0x70", "label": "0x70" } ] },
              { "id": "mux_ch", "name": "Channel", "type": "enum", "default": -1, "rebuild": true,
                "options": [ { "v": -1, "label": "Main" }, { "v": 1, "label": "1" }, { "v": 2, "label": "2" } ] } ],
  "resources": [ "i2c:{mux_ch}:{addr}" ]
} );

static const char kMotorDesc[] = CZ_JSON( {
  "name": "Motor",
  "category": "output",
  "summary": "Stand-in for the motor node",
  "inputs": [ { "id": "enable", "name": "Enable", "type": "bool", "default": true },
              { "id": "speed", "name": "Speed", "type": "num", "unit": "%" } ],
  "resources": [ "motor" ]
} );

static const node_type_t kButton = { .type = "fbtn", .rev = 1, .descriptor = kButtonDesc, .tick = noTick };
static const node_type_t kLed    = { .type = "fled", .rev = 1, .descriptor = kLedDesc, .tick = noTick };
static const node_type_t kI2c    = { .type = "fi2c", .rev = 1, .descriptor = kI2cDesc, .tick = noTick };
static const node_type_t kMotor  = { .type = "motor", .rev = 1, .descriptor = kMotorDesc, .tick = noTick };

static void addTestTypes( void ) {

  TEST_ASSERT_EQUAL_STRING( "ok", errName( catalogAddNative( &kButton, NULL ) ) );
  TEST_ASSERT_EQUAL_STRING( "ok", errName( catalogAddNative( &kLed, NULL ) ) );
  TEST_ASSERT_EQUAL_STRING( "ok", errName( catalogAddNative( &kI2c, NULL ) ) );
  if ( !catalogFind( "motor" ) ) {

    TEST_ASSERT_EQUAL_STRING( "ok", errName( catalogAddNative( &kMotor, NULL ) ) );
  }
}

// Validates a document made of a node list and a link list (single quotes), with an optional i2c block.
static const problems_t * check( const char * t_i2c, const char * t_nodes, const char * t_links ) {

  static char json[4096];
  snprintf( json, sizeof json, "{'caznic':1,'id':'t','name':'T',%s%s'nodes':[%s],'links':[%s]}", t_i2c ? t_i2c : "",
            t_i2c ? "," : "", t_nodes, t_links );
  return graphEnvValidate( json );
}

static void expectRule( const problems_t * t_list, severity_t t_sev, const char * t_rule, bool t_present, int t_line ) {

  char msg[600];
  snprintf( msg, sizeof msg, "line %d, rule %s: %s", t_line, t_rule, describeProblems( t_list ) );
  TEST_ASSERT_EQUAL_MESSAGE( t_present, hasProblem( t_list, t_sev, t_rule ), msg );
}
#define EXPECT_ERROR( t_list, t_rule ) expectRule( ( t_list ), SEV_ERROR, ( t_rule ), true, __LINE__ )
#define EXPECT_NO_ERROR( t_list, t_rule ) expectRule( ( t_list ), SEV_ERROR, ( t_rule ), false, __LINE__ )
#define EXPECT_WARNING( t_list, t_rule ) expectRule( ( t_list ), SEV_WARNING, ( t_rule ), true, __LINE__ )
#define EXPECT_NO_WARNING( t_list, t_rule ) expectRule( ( t_list ), SEV_WARNING, ( t_rule ), false, __LINE__ )

// ---------------------------------------------------------------- resources

static void test_resource_buttons( void ) {

  addTestTypes();
  const problems_t * p = check( NULL, "{'id':'b1','type':'fbtn','params':{'button':'trig'}},"
                                      "{'id':'b2','type':'fbtn','params':{'button':'trig'}}",
                                "" );
  EXPECT_ERROR( p, "resource" );
  const problem_t * r = findProblem( p, "resource" );
  TEST_ASSERT_EQUAL_STRING( "b2", r->node );
  TEST_ASSERT_EQUAL_STRING( "Button TRIG is already used by \"b1\"", r->msg );
  p = check( NULL, "{'id':'b1','type':'fbtn','params':{'button':'trig'}},{'id':'b2','type':'fbtn','params':{'button':'aux'}}",
             "" );
  EXPECT_NO_ERROR( p, "resource" );
}

static void test_resource_led_ranges( void ) {

  addTestTypes();
  const problems_t * p = check( NULL, "{'id':'a','type':'fled','params':{'first':0,'count':10}},"
                                      "{'id':'b','type':'fled','params':{'first':5,'count':10}}",
                                "" );
  EXPECT_ERROR( p, "resource" );
  TEST_ASSERT_EQUAL_STRING( "LED pixels 5 to 14 is already used by \"a\"", findProblem( p, "resource" )->msg );
  p = check( NULL, "{'id':'a','type':'fled','params':{'first':0,'count':10}},{'id':'b','type':'fled','params':{'first':10,'count':10}}",
             "" );
  EXPECT_NO_ERROR( p, "resource" );
  EXPECT_NO_ERROR( p, "limits" );
  p = check( NULL, "{'id':'a','type':'fled','params':{'first':200,'count':100}}", "" );
  EXPECT_ERROR( p, "limits" );
  p = check( NULL, "{'id':'a','type':'fled','params':{'first':0,'count':256}}", "" );
  EXPECT_NO_ERROR( p, "limits" );
}

static void test_resource_i2c( void ) {

  addTestTypes();
  // The main segment is visible behind every multiplexer channel.
  const char *       mux = "'i2c':{'mux':'0x70'}";
  const problems_t * p   = check( mux, "{'id':'a','type':'fi2c','params':{'addr':'0x44'}},"
                                         "{'id':'b','type':'fi2c','params':{'addr':'0x44','mux_ch':2}}",
                                  "" );
  EXPECT_ERROR( p, "resource" );
  TEST_ASSERT_EQUAL_STRING( "I2C address 0x44 on channel 2 is already used by \"a\"", findProblem( p, "resource" )->msg );
  p = check( mux, "{'id':'a','type':'fi2c','params':{'addr':'0x44','mux_ch':1}},{'id':'b','type':'fi2c','params':{'addr':'0x44','mux_ch':2}}",
             "" );
  EXPECT_NO_ERROR( p, "resource" );
  EXPECT_NO_ERROR( p, "i2c_mux" );
  p = check( NULL, "{'id':'a','type':'fi2c','params':{'addr':'0x44','mux_ch':1}}", "" );
  EXPECT_ERROR( p, "i2c_mux" );
  p = check( NULL, "{'id':'a','type':'fi2c','params':{'addr':'0x45'}}", "" );
  EXPECT_ERROR( p, "resource" );  // the on-board INA237
  p = check( mux, "{'id':'a','type':'fi2c','params':{'addr':'0x70','mux_ch':1}}", "" );
  EXPECT_ERROR( p, "resource" );  // the multiplexer itself
  p = check( NULL, "{'id':'a','type':'fi2c','params':{'addr':'0x70'}}", "" );
  EXPECT_NO_ERROR( p, "resource" );  // free without a multiplexer
}

static void test_resource_motor_and_invalid_params( void ) {

  addTestTypes();
  const problems_t * p = check( NULL, "{'id':'m1','type':'motor'},{'id':'m2','type':'motor'}", "" );
  EXPECT_ERROR( p, "resource" );
  TEST_ASSERT_EQUAL_STRING( "m2", findProblem( p, "resource" )->node );
  // A node with an invalid parameter claims nothing (no follow-up resource error).
  p = check( NULL, "{'id':'b1','type':'fbtn','params':{'button':'trig'}},{'id':'b2','type':'fbtn','params':{'button':'nope'}}",
             "" );
  EXPECT_ERROR( p, "param" );
  EXPECT_NO_ERROR( p, "resource" );
}

// ---------------------------------------------------------------- drivers

static const char kDrvDesc[] = CZ_JSON( {
  "name": "Test driver",
  "category": "device",
  "summary": "Draws 40 mA",
  "driver": { "id": "fake", "version": "1.0.0", "kind": "sensor", "i2c": { "addr": [ "0x44" ], "current_ma": 40 } },
  "outputs": [ { "id": "value", "name": "Value", "type": "num" } ]
} );

static const node_type_t kDrvAdapter = { .type = "driver", .rev = 1, .descriptor = "{}", .tick = noTick };

static const problems_t * checkDrivers( int t_count ) {

  char nodes[600] = "";
  for ( int k = 0; k < t_count; ++k ) {

    char one[48];
    snprintf( one, sizeof one, "%s{'id':'d%d','type':'drv:fake'}", k ? "," : "", k );
    strcat( nodes, one );
  }
  return check( NULL, nodes, "" );
}

static void test_driver_limits_and_rail_budget( void ) {

  catalog_driver_t drv = { .type = "drv:fake", .rev = 1, .vt = &kDrvAdapter, .descriptor = jsonParse( kDrvDesc, strlen( kDrvDesc ) ) };
  TEST_ASSERT_EQUAL_STRING( "ok", errName( catalogAddDriver( &drv, NULL ) ) );
  const problems_t * p = checkDrivers( 6 );  // 240 mA
  EXPECT_NO_WARNING( p, "rail_budget" );
  EXPECT_NO_ERROR( p, "limits" );
  p = checkDrivers( 7 );  // 280 mA
  EXPECT_WARNING( p, "rail_budget" );
  EXPECT_NO_ERROR( p, "limits" );
  p = checkDrivers( 9 );
  EXPECT_ERROR( p, "limits" );
  p = check( NULL, "{'id':'s','type':'drv:sht99'}", "" );
  EXPECT_ERROR( p, "unknown_type" );
  TEST_ASSERT_EQUAL_STRING( "Driver \"sht99\" is not installed", findProblem( p, "unknown_type" )->msg );
  TEST_ASSERT_EQUAL_STRING( "s", findProblem( p, "unknown_type" )->node );
}

// ---------------------------------------------------------------- warnings

static void test_warning_unused_output( void ) {

  addTestTypes();
  const problems_t * p = check( NULL, "{'id':'c','type':'const_num'},{'id':'m','type':'math'},{'id':'s','type':'fi2c','params':{'addr':'0x44'}}",
                                "['c.out','m.a']" );
  EXPECT_WARNING( p, "unused_output" );
  TEST_ASSERT_EQUAL_STRING( "m", findProblem( p, "unused_output" )->node );  // c feeds m; device nodes never warn
  uint16_t warned = 0;
  for ( uint16_t k = 0; k < p->count; ++k ) {

    warned += 0 == strcmp( p->items[k].rule, "unused_output" );
  }
  TEST_ASSERT_EQUAL_UINT16( 1, warned );
}

static void test_warning_motor( void ) {

  addTestTypes();
  const problems_t * p = check( NULL, "{'id':'c','type':'const_num'}", "" );
  EXPECT_WARNING( p, "no_motor" );
  p = check( NULL, "{'id':'c','type':'const_num','params':{'value':80}},{'id':'m','type':'motor'}", "['c.out','m.speed']" );
  EXPECT_NO_WARNING( p, "no_motor" );
  EXPECT_WARNING( p, "motor_always_on" );
  TEST_ASSERT_EQUAL_STRING( "m", findProblem( p, "motor_always_on" )->node );
  p = check( NULL, "{'id':'c','type':'const_num'},{'id':'b','type':'fbtn','params':{'button':'trig'}},{'id':'m','type':'motor'}",
             "['c.out','m.speed'],['b.pressed','m.enable']" );
  EXPECT_NO_WARNING( p, "motor_always_on" );
  p = check( NULL, "{'id':'c','type':'const_num'},{'id':'s','type':'smooth'},{'id':'m','type':'motor'}",
             "['c.out','s.in'],['s.out','m.speed']" );
  EXPECT_NO_WARNING( p, "motor_always_on" );  // the speed is computed
  p = check( NULL, "{'id':'m','type':'motor'}", "" );
  EXPECT_NO_WARNING( p, "motor_always_on" );  // unconnected speed: 0
}

static void test_warning_menu( void ) {

  addTestTypes();
  TEST_ASSERT_EQUAL_INT( 0, drvRegistryLoadBundled( g_embeddedDrivers, g_embeddedDriverCount, NULL ) );
  static const char kSteps[] = "{'id':'p','type':'button','params':{'button':'plus'}},{'id':'l','type':'levels'},"
                               "{'id':'t','type':'button'},{'id':'d','type':'drv:ssd1306_128x64'}";
  // With a display, PLUS + MINUS open the menu: a step on `pressed` of PLUS or MINUS fires then too.
  const problems_t * p = check( NULL, kSteps, "['p.pressed','l.up'],['t.pressed','l.down']" );
  EXPECT_WARNING( p, "menu_buttons" );
  TEST_ASSERT_EQUAL_STRING( "p", findProblem( p, "menu_buttons" )->node );
  p = check( NULL, kSteps, "['p.click','l.up'],['t.pressed','l.down']" );
  EXPECT_NO_WARNING( p, "menu_buttons" );
  p = check( NULL, "{'id':'p','type':'button','params':{'button':'plus'}},{'id':'l','type':'levels'}", "['p.pressed','l.up']" );
  EXPECT_NO_WARNING( p, "menu_buttons" );  // no display, no menu
  // The menu's display must be one.
  p = check( "'menu':{'display':'c'}", "{'id':'c','type':'const_num'},{'id':'d','type':'drv:ssd1306_128x64'}", "" );
  EXPECT_WARNING( p, "menu_display" );
  p = check( "'menu':false", "{'id':'p','type':'button','params':{'button':'minus'}},{'id':'l','type':'levels'},"
             "{'id':'d','type':'drv:ssd1306_128x64'}", "['p.pressed','l.up']" );
  EXPECT_NO_WARNING( p, "menu_display" );
  EXPECT_NO_WARNING( p, "menu_buttons" );  // the menu is off
}

// ---------------------------------------------------------------- order and positions

static void test_order_and_expression_position( void ) {

  problem_t  items[kCap];
  problems_t list;
  problemsInit( &list, items, kCap );
  char * text = graphEnvJson( "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'z','type':'const_num'},"
                              "{'id':'p','type':'previous'},{'id':'a','type':'math'},{'id':'b','type':'math'}],"
                              "'links':[['z.out','b.a'],['b.out','p.in'],['p.out','a.a'],['a.out','b.b']]}" );
  config_t * cfg = configParse( text, strlen( text ), &list );
  TEST_ASSERT_TRUE_MESSAGE( validateConfig( cfg, &list ), describeProblems( &list ) );
  uint16_t order[4];
  TEST_ASSERT_EQUAL_UINT16( 4, validateOrder( cfg, order ) );
  // previous (p) is a source; then ties by id: a (after p), z, b (after a and z).
  static const char * const kOrder[] = { "p", "a", "z", "b" };
  for ( int k = 0; k < 4; ++k ) {

    TEST_ASSERT_EQUAL_STRING( kOrder[k], cfg->nodes[order[k]].id );
  }
  TEST_ASSERT_TRUE( validateIsDelay( cfg, 1 ) );
  TEST_ASSERT_FALSE( validateIsDelay( cfg, 2 ) );
  configFree( cfg );
  memFree( text );
  const problems_t * p = check( NULL, "{'id':'e','type':'expression','params':{'expr':'a + (b * '}}", "" );
  EXPECT_ERROR( p, "expr" );
  const problem_t * e = findProblem( p, "expr" );
  TEST_ASSERT_EQUAL_STRING( "e", e->node );
  TEST_ASSERT_EQUAL_STRING( "expr", e->param );
  TEST_ASSERT_TRUE( e->col > 0 );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_corpus );
  RUN_TEST( test_resource_buttons );
  RUN_TEST( test_resource_led_ranges );
  RUN_TEST( test_resource_i2c );
  RUN_TEST( test_resource_motor_and_invalid_params );
  RUN_TEST( test_driver_limits_and_rail_budget );
  RUN_TEST( test_warning_unused_output );
  RUN_TEST( test_warning_motor );
  RUN_TEST( test_warning_menu );
  RUN_TEST( test_order_and_expression_position );
  return UNITY_END();
}
