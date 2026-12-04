// test_code_load.c – The loader's rules for code packages (package-1, M23 contract §2.6): every manifest rule with
// its path and message, the model a valid package gives, and the node type descriptor (§2.9).
#include <stdio.h>
#include <string.h>

#include "base/json.h"
#include "base/mem.h"
#include "caznic/limits.h"
#include "driver/drv_load.h"
#include "test_env.h"
#include "unity.h"

#define SHA "f72896fd7305c01eaf09f4b17197fd041cb1f084723576513ebdddf1dff9aa7a"

// A logic package and an I2C actuator that load; the rules below each change one thing.
static const char kLogic[] =
  "{'driver':1,'id':'t_pkg','version':'1.0.0','name':'Pkg','summary':'Test','bus':'none','category':'logic',"
  "'period_ms':20,'params':[{'id':'gain','name':'Gain','type':'num','default':1,'min':-100,'max':100,'live':true},"
  "{'id':'prefix','name':'Prefix','type':'text','default':'n=','max_len':8}],"
  "'inputs':[{'id':'in','name':'In','type':'num','default':0},{'id':'on','name':'On','type':'bool','default':false}],"
  "'outputs':[{'id':'out','name':'Out','type':'num'},{'id':'label','name':'Label','type':'text'}],"
  "'safe':{'in':0},'code':{'abi':1,'wasm_sha256':'" SHA "'},"
  "'tests':[{'name':'t','steps':[{'after_ms':20}]}]}";

static const char kAct[] =
  "{'driver':1,'id':'t_act','version':'1.0.0','name':'Act','summary':'Test','bus':'i2c',"
  "'i2c':{'addr':['0x40','0x41'],'aux':['0x70']},'category':'actuator','period_ms':50,'write':{'min_ms':20},"
  "'inputs':[{'id':'pos','name':'Pos','type':'num','default':0}],'outputs':[{'id':'at','name':'At','type':'num'}],"
  "'actuator':{'moves':'the arm','safe':['FD 10']},'code':{'abi':1,'wasm_sha256':'" SHA "','native':false},"
  "'tests':[{'name':'t','init':[],'safe':['w FD 10']}]}";

static char s_text[kMaxDriverBytes + 2048];

// t_base with the first t_from replaced by t_to, in double quotes.
static const char * variant( const char * t_base, const char * t_from, const char * t_to ) {

  const char * at = strstr( t_base, t_from );
  TEST_ASSERT_NOT_NULL_MESSAGE( at, t_from );
  size_t head = (size_t)( at - t_base );
  snprintf( s_text, sizeof s_text, "%.*s%s%s", (int)head, t_base, t_to, at + strlen( t_from ) );
  for ( char * c = s_text; *c; ++c ) {

    *c = '\'' == *c ? '"' : *c;
  }
  return s_text;
}

static problem_t  s_items[16];
static problems_t s_problems;

static err_t load( const char * t_text, drv_model_t ** t_m ) {

  problemsInit( &s_problems, s_items, 16 );
  return drvLoad( t_text, strlen( t_text ), true, t_m, &s_problems );
}

// The text does not load, with a problem at t_path whose message contains t_part.
static void expectBadAt( const char * t_text, const char * t_path, const char * t_part, int t_line ) {

  drv_model_t * m   = NULL;
  err_t         err = load( t_text, &m );
  char          msg[200];
  snprintf( msg, sizeof msg, "line %d: wanted %s \"%s\", first problem: %s %s", t_line, t_path, t_part,
            s_problems.count ? s_items[0].path : "-", s_problems.count ? s_items[0].msg : "-" );
  if ( ERR_OK == err ) {

    drvModelFree( m );
  }
  TEST_ASSERT_EQUAL_MESSAGE( ERR_INVALID_DRIVER, err, msg );
  bool found = false;
  for ( int k = 0; k < s_problems.count && k < 16; ++k ) {

    found = found || ( 0 == strcmp( s_items[k].path, t_path ) && strstr( s_items[k].msg, t_part ) );
  }
  TEST_ASSERT_TRUE_MESSAGE( found, msg );
}

#define BAD( t_base, t_from, t_to, t_path, t_part ) \
  expectBadAt( variant( ( t_base ), ( t_from ), ( t_to ) ), ( t_path ), ( t_part ), __LINE__ )

static drv_model_t * loadOk( const char * t_text ) {

  drv_model_t * m = NULL;
  err_t         err = load( t_text, &m );
  TEST_ASSERT_EQUAL_MESSAGE( ERR_OK, err, s_problems.count ? s_items[0].msg : "?" );
  return m;
}

void setUp( void ) { testEnvBase(); }

void tearDown( void ) {}

// ---------------------------------------------------------------- valid packages

static void test_logic_package_model( void ) {

  drv_model_t * m = loadOk( variant( kLogic, "", "" ) );
  TEST_ASSERT_TRUE( m->isCode );
  TEST_ASSERT_EQUAL_UINT8( DRV_BUS_NONE, m->bus );
  TEST_ASSERT_EQUAL_STRING( "logic", m->kind );
  TEST_ASSERT_EQUAL_UINT32( 20, m->periodMs );
  TEST_ASSERT_EQUAL_STRING( SHA, m->sha256 );
  TEST_ASSERT_EQUAL_UINT8( DRV_CODE_NONE, m->backend );  // the registry chooses it
  TEST_ASSERT_EQUAL_UINT8( 2, m->paramCount );
  TEST_ASSERT_EQUAL_UINT8( 8, m->paramTextMax[1] );
  TEST_ASSERT_TRUE( m->paramLive[0] );
  TEST_ASSERT_EQUAL_UINT8( 2, m->inCount );
  TEST_ASSERT_EQUAL_UINT8( 2, m->outCount );
  TEST_ASSERT_FALSE( m->commands );  // no bus: nothing to command
  TEST_ASSERT_FALSE( m->actuator );
  drvModelFree( m );
}

static void test_actuator_package_model( void ) {

  drv_model_t * m = loadOk( variant( kAct, "", "" ) );
  TEST_ASSERT_EQUAL_UINT8( DRV_BUS_I2C, m->bus );
  TEST_ASSERT_TRUE( m->actuator );
  TEST_ASSERT_TRUE( m->commands );  // code is opaque
  TEST_ASSERT_EQUAL_UINT32( 50, m->periodMs );
  TEST_ASSERT_EQUAL_UINT32( 20, m->writeMinMs );
  drvModelFree( m );
}

static const cJSON * driverOf( const drv_model_t * t_m ) { return jsonGet( t_m->descriptor, "driver" ); }

// §2.9: category custom for logic, device with a bus; the code block follows the back end the registry chose.
static void test_descriptor( void ) {

  drv_model_t * m = loadOk( variant( kLogic, "", "" ) );
  TEST_ASSERT_EQUAL_STRING( "custom", jsonStr( m->descriptor, "category", "" ) );
  TEST_ASSERT_EQUAL_STRING( "logic", jsonStr( driverOf( m ), "kind", "" ) );
  drvModelSetBackend( m, DRV_CODE_WASM, 1234 );
  const cJSON * code = jsonGet( driverOf( m ), "code" );
  TEST_ASSERT_EQUAL_INT( 1, (int)jsonNum( code, "abi", 0 ) );
  TEST_ASSERT_EQUAL_STRING( "wasm", jsonStr( code, "backend", "" ) );
  TEST_ASSERT_EQUAL_INT( 1234, (int)jsonNum( code, "bytes", 0 ) );
  TEST_ASSERT_EQUAL_STRING( SHA, jsonStr( code, "sha256", "" ) );
  TEST_ASSERT_EQUAL_INT( 20, (int)jsonNum( code, "period_ms", 0 ) );
  drvModelSetBackend( m, DRV_CODE_NATIVE, 1234 );
  code = jsonGet( driverOf( m ), "code" );
  TEST_ASSERT_EQUAL_STRING( "native", jsonStr( code, "backend", "" ) );
  TEST_ASSERT_EQUAL_INT( 0, (int)jsonNum( code, "bytes", -1 ) );
  TEST_ASSERT_EQUAL_STRING( "", jsonStr( code, "sha256", "?" ) );
  TEST_ASSERT_EQUAL_INT( 0, cJSON_GetArraySize( jsonGet( m->descriptor, "resources" ) ) );  // logic claims nothing
  drvModelFree( m );

  m = loadOk( variant( kAct, "", "" ) );
  TEST_ASSERT_EQUAL_STRING( "device", jsonStr( m->descriptor, "category", "" ) );
  TEST_ASSERT_TRUE( cJSON_IsTrue( jsonGet( driverOf( m ), "commands" ) ) );
  TEST_ASSERT_EQUAL_STRING( "the arm", jsonStr( jsonGet( driverOf( m ), "actuator" ), "moves", "" ) );
  char * res = cJSON_PrintUnformatted( jsonGet( m->descriptor, "resources" ) );
  TEST_ASSERT_NOT_NULL( strstr( res, "70" ) );  // aux addresses are resources too
  cJSON_free( res );
  drvModelFree( m );
}

static void test_text_param_and_native_flag_load( void ) {

  drv_model_t * m = loadOk( variant( kLogic, "'max_len':8", "'max_len':31" ) );
  drvModelFree( m );
  m = loadOk( variant( kAct, "'native':false", "'native':true" ) );
  drvModelFree( m );
  m = loadOk( variant( kLogic, "{", "{'$schema':'../../schema/package-1.schema.json'," ) );
  drvModelFree( m );
}

// ---------------------------------------------------------------- keys

static void test_unknown_and_forbidden_keys( void ) {

  BAD( kLogic, "'tests':", "'colour':1,'tests':", "/colour", "unknown key" );
  static const char * const kForbidden[] = { "requires", "vars", "detect", "init", "poll", "deinit", "seq", "display" };
  for ( size_t k = 0; k < sizeof kForbidden / sizeof kForbidden[0]; ++k ) {

    char to[64], path[32];
    snprintf( to, sizeof to, "'%s':1,'tests':", kForbidden[k] );
    snprintf( path, sizeof path, "/%s", kForbidden[k] );
    BAD( kLogic, "'tests':", to, path, "is not part of a code package" );
  }
}

static void test_size_limit( void ) {

  static char big[kMaxDriverBytes + 4096];
  const char * base = variant( kLogic, "", "" );
  size_t       n    = strlen( base );
  memcpy( big, base, n - 1 );
  memset( big + n - 1, ' ', kMaxDriverBytes );  // whitespace: still valid JSON, but too large
  big[n - 1 + kMaxDriverBytes] = '}';
  big[n + kMaxDriverBytes]     = 0;
  drv_model_t * m              = NULL;
  TEST_ASSERT_NOT_EQUAL( ERR_OK, load( big, &m ) );
  TEST_ASSERT_NOT_NULL( strstr( s_items[0].msg, "larger than 16384" ) );
}

static void test_ids( void ) {

  BAD( kLogic, "'t_pkg'", "'T_pkg'", "/id", "id must match" );
  BAD( kLogic, "'t_pkg'", "'t'", "/id", "id must match" );
  BAD( kLogic, "'t_pkg'", "'t_pkg_is_far_too_long_xyz'", "/id", "1 to 24 characters" );
  BAD( kLogic, "{'id':'in'", "{'id':'In'", "/inputs/0", "must match" );
  BAD( kLogic, "{'id':'gain'", "{'id':'addr'", "/params/0", "is used twice or reserved" );
}

// ---------------------------------------------------------------- bus and category

static void test_bus( void ) {

  BAD( kLogic, "'bus':'none',", "", "/bus", "\"bus\" is required" );
  BAD( kLogic, "'bus':'none'", "'bus':'can'", "/bus", "\"bus\" is required" );
  BAD( kAct, "'i2c':{'addr':['0x40','0x41'],'aux':['0x70']},", "", "/i2c", "needs its \"i2c\" settings object" );
  BAD( kLogic, "'category'", "'i2c':{'addr':['0x40']},'category'", "/i2c", "belongs to bus \"i2c\", this package uses \"none\"" );
  BAD( kAct, "'category'", "'uart':{'baud':9600},'category'", "/uart", "belongs to bus \"uart\"" );
  BAD( kAct, "'bus':'i2c','i2c':{'addr':['0x40','0x41'],'aux':['0x70']}",
       "'bus':'spi','spi':{'hz':1000000,'mode':0,'cs':'io10','dc':'io2','current_ma':2}", "/spi/dc",
       "a code package has no D/C line" );
}

static void test_category( void ) {

  BAD( kLogic, "'category':'logic'", "'category':'sensor'", "/category", "a package with bus \"none\" has category \"logic\"" );
  BAD( kAct, "'category':'actuator'", "'category':'logic'", "/category", "category must be sensor, input, light, io or actuator" );
  BAD( kAct, "'category':'actuator'", "'category':'display'", "/category", "category must be" );
}

// ---------------------------------------------------------------- period, write

static void test_period_and_write( void ) {

  BAD( kLogic, "'period_ms':20,", "", "/period_ms", "period_ms is required, an integer from 10 to 60000" );
  BAD( kLogic, "'period_ms':20", "'period_ms':5", "/period_ms", "period_ms is required" );
  BAD( kLogic, "'period_ms':20", "'period_ms':60001", "/period_ms", "period_ms is required" );
  BAD( kLogic, "'period_ms':20", "'period_ms':20.5", "/period_ms", "period_ms is required" );
  BAD( kAct, "'write':{'min_ms':20}", "'write':20", "/write", "\"write\" is { \"min_ms\": 0–60000 }" );
  BAD( kAct, "'write':{'min_ms':20}", "'write':{'min_ms':-1}", "/write/min_ms", "min_ms must be an integer from 0 to 60000" );
  BAD( kAct, "'write':{'min_ms':20}", "'write':{'min_ms':60001}", "/write/min_ms", "min_ms must be" );
  BAD( kAct, "'write':{'min_ms':20}", "'write':{'min_ms':20,'ops':[]}", "/write", "unknown key \"ops\"" );
}

// ---------------------------------------------------------------- params and ports

static void test_params( void ) {

  char many[2048] = "'params':[";
  for ( int k = 0; k < 17; ++k ) {

    size_t n = strlen( many );
    snprintf( many + n, sizeof many - n, "%s{'id':'p%d','name':'P','type':'num','default':0}", k ? "," : "", k );
  }
  strcat( many, "]," );
  const char * from = strstr( kLogic, "'params':" );
  const char * to   = strstr( kLogic, "'inputs':" );
  char         cut[1024];
  snprintf( cut, sizeof cut, "%.*s", (int)( to - from ), from );
  BAD( kLogic, cut, many, "/params/16", "at most 16 parameters" );
  BAD( kLogic, ",'max_len':8", "", "/params/1", "a text parameter needs max_len from 1 to 31" );
  BAD( kLogic, "'max_len':8", "'max_len':32", "/params/1", "max_len from 1 to 31" );
  BAD( kLogic, "'max_len':8", "'max_len':0", "/params/1", "max_len from 1 to 31" );
  BAD( kLogic, "'max_len':8", "'max_len':1", "/params/1", "a text parameter needs a default of at most max_len bytes" );
  BAD( kLogic, "'type':'text','default':'n='", "'type':'text','default':3", "/params/1", "default of at most max_len" );
  BAD( kLogic, "'type':'text','default':'n='", "'type':'string','default':'n='", "/params/1",
       "parameters are num, bool, enum, color or text" );
}

static void test_ports( void ) {

  BAD( kLogic, "{'id':'on','name':'On','type':'bool','default':false}", "{'id':'on','name':'On','type':'text','default':''}",
       "/inputs/1", "inputs are num, bool or color" );
  BAD( kLogic, "{'id':'label','name':'Label','type':'text'}", "{'id':'label','name':'Label','type':'enum'}",
       "/outputs/1", "outputs are num, bool, color or text" );
  char many[4096] = "'outputs':[";
  for ( int k = 0; k < 23; ++k ) {

    size_t n = strlen( many );
    snprintf( many + n, sizeof many - n, "%s{'id':'o%d','name':'O','type':'num'}", k ? "," : "", k );
  }
  strcat( many, "]," );
  const char * from = strstr( kLogic, "'outputs':" );
  const char * to   = strstr( kLogic, "'safe':" );
  char         cut[512];
  snprintf( cut, sizeof cut, "%.*s", (int)( to - from ), from );
  BAD( kLogic, cut, many, "/outputs/22", "at most 24 ports" );  // 2 inputs + 22 outputs fit
}

static void test_safe_values( void ) {

  BAD( kLogic, "'safe':{'in':0}", "'safe':{'nope':0}", "/safe/nope", "is not an input" );
  BAD( kLogic, "'safe':{'in':0}", "'safe':{'on':5}", "/safe/on", "does not fit the port type" );
}

// ---------------------------------------------------------------- actuator

static void test_actuator_rules( void ) {

  BAD( kLogic, "'code':", "'actuator':{'moves':'x','safe':['FD 10']},'code':", "/actuator",
       "only a package with category \"actuator\" and a bus has an \"actuator\" block" );
  BAD( kAct, "'category':'actuator'", "'category':'io'", "/actuator", "only a package with category \"actuator\"" );
  BAD( kAct, "'safe':['w FD 10']", "'poll':['w 00']", "/actuator/safe",
       "an actuator needs a test vector with a \"safe\" transcript proving these bytes" );
  BAD( kAct, "'safe':['FD 10']", "'safe':[]", "/actuator/safe", "\"safe\" lists 1 to 4 byte templates" );
  BAD( kAct, "'safe':['FD 10']", "'safe':['FD 10','FD 10','FD 10','FD 10','FD 10']", "/actuator/safe", "1 to 4" );
  BAD( kAct, "'moves':'the arm'", "'moves':''", "/actuator/moves", "" );
}

// ---------------------------------------------------------------- code and tests

static void test_code_block( void ) {

  BAD( kLogic, "'code':{'abi':1,'wasm_sha256':'" SHA "'}", "'code':'yes'", "/code", "\"code\" is { \"abi\": 1" );
  BAD( kLogic, "'abi':1", "'abi':2", "/code/abi", "abi must be 1" );
  BAD( kLogic, "'abi':1,", "", "/code/abi", "abi must be 1" );
  BAD( kLogic, "'" SHA "'", "'F72896FD7305C01EAF09F4B17197FD041CB1F084723576513EBDDDF1DFF9AA7A'", "/code/wasm_sha256",
       "wasm_sha256 is the SHA-256 of the module: 64 lower-case hex digits" );
  BAD( kLogic, "'" SHA "'", "'f72896fd'", "/code/wasm_sha256", "64 lower-case hex digits" );
  BAD( kLogic, ",'wasm_sha256':'" SHA "'", "", "/code/wasm_sha256", "64 lower-case hex digits" );
  BAD( kAct, "'native':false", "'native':'yes'", "/code/native", "native is true or false" );
  BAD( kAct, "'native':false", "'native':false,'entry':'x'", "/code", "unknown key \"entry\"" );
}

static void test_tests_required( void ) {

  BAD( kLogic, ",'tests':[{'name':'t','steps':[{'after_ms':20}]}]", "", "/tests",
       "a code package needs \"tests\": at least one test vector" );
  BAD( kLogic, "'tests':[{'name':'t','steps':[{'after_ms':20}]}]", "'tests':[]", "/tests", "at least one test vector" );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_logic_package_model );
  RUN_TEST( test_actuator_package_model );
  RUN_TEST( test_descriptor );
  RUN_TEST( test_text_param_and_native_flag_load );
  RUN_TEST( test_unknown_and_forbidden_keys );
  RUN_TEST( test_size_limit );
  RUN_TEST( test_ids );
  RUN_TEST( test_bus );
  RUN_TEST( test_category );
  RUN_TEST( test_period_and_write );
  RUN_TEST( test_params );
  RUN_TEST( test_ports );
  RUN_TEST( test_safe_values );
  RUN_TEST( test_actuator_rules );
  RUN_TEST( test_code_block );
  RUN_TEST( test_tests_required );
  return UNITY_END();
}
