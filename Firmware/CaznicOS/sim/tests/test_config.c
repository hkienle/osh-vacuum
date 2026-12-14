// test_config.c – Node type descriptors and the catalog, parameter values, and configuration parsing (PLAN §4.4–§4.7):
// every native descriptor is valid, descriptor errors carry JSON paths, parameter types parse and print, and the
// configuration parser reports `format` / `limits` problems while keeping the document intact.
#include <string.h>

#include "base/json.h"
#include "base/mem.h"
#include "graph/catalog.h"
#include "graph/config.h"
#include "graph/descriptor.h"
#include "graph/params.h"
#include "graph_env.h"
#include "unity.h"

void setUp( void ) { graphEnvSetUp(); }

void tearDown( void ) { graphEnvTearDown(); }

static const char * kHead = "{'caznic':1,'id':'t','name':'T',";

// ---------------------------------------------------------------- catalog

static void test_native_catalog_shape( void ) {

  static const char * const kKeys[] = { "type", "rev", "name", "category", "summary", "source",
                                        "inputs", "outputs", "params", "resources" };
  cJSON *                   cat     = catalogJson();
  TEST_ASSERT_EQUAL_INT( catalogCount(), cJSON_GetArraySize( cat ) );
  TEST_ASSERT_TRUE( catalogCount() >= 32 );
  const cJSON * it;
  cJSON_ArrayForEach( it, cat ) {

    for ( size_t k = 0; k < sizeof kKeys / sizeof kKeys[0]; ++k ) {

      TEST_ASSERT_NOT_NULL_MESSAGE( cJSON_GetObjectItemCaseSensitive( it, kKeys[k] ), kKeys[k] );
    }
    TEST_ASSERT_EQUAL_STRING( "native", jsonStr( it, "source", "" ) );
    TEST_ASSERT_EQUAL_STRING( "type", it->child->string );  // type and rev lead, source closes
    TEST_ASSERT_EQUAL_STRING( "source", cJSON_GetArrayItem( it, cJSON_GetArraySize( it ) - 1 )->string );
    const char * category = jsonStr( it, "category", "" );
    bool         known = false;
    for ( size_t c = 0; c < sizeof g_nodeCategories / sizeof g_nodeCategories[0]; ++c ) {

      known |= 0 == strcmp( category, g_nodeCategories[c] );
    }
    TEST_ASSERT_TRUE_MESSAGE( known, category );
    for ( const cJSON * other = it->next; other; other = other->next ) {

      TEST_ASSERT_TRUE( 0 != strcmp( jsonStr( it, "type", "" ), jsonStr( other, "type", "" ) ) );
    }
  }
  TEST_ASSERT_EQUAL_STRING( "button", jsonStr( cJSON_GetArrayItem( cat, 0 ), "type", "" ) );  // node_list.def order
  cJSON_Delete( cat );
  const catalog_entry_t * select = catalogFind( "select" );
  TEST_ASSERT_EQUAL_INT( 0, select->desc.inputs[1].param );  // port "a" takes its default from parameter "a"
  TEST_ASSERT_EQUAL_STRING( "\x7F", catalogFind( "hsv" )->desc.inputs[0].unit );  // "°" in internal text form
}

static const char kExtraDescriptor[] = CZ_JSON( { "name": "Extra", "category": "math", "summary": "x" } );

static const node_type_t kExtra = { .type = "extra", .rev = 1, .descriptor = kExtraDescriptor };

static void test_catalog_hash_and_lifecycle( void ) {

  uint32_t before = catalogHash();
  TEST_ASSERT_EQUAL_STRING( "ok", errName( catalogAddNative( &kExtra, NULL ) ) );
  TEST_ASSERT_EQUAL_STRING( "exists", errName( catalogAddNative( &kExtra, NULL ) ) );
  uint32_t with = catalogHash();
  TEST_ASSERT_NOT_EQUAL( before, with );
  const catalog_entry_t * e = catalogFind( "extra" );
  TEST_ASSERT_EQUAL_INT( 0, cJSON_GetArraySize( cJSON_GetObjectItemCaseSensitive( e->json, "inputs" ) ) );  // filled in
  catalogRetain( e );                                  // a graph still uses it
  TEST_ASSERT_TRUE( catalogRemove( "extra" ) );
  TEST_ASSERT_NULL( catalogFind( "extra" ) );
  TEST_ASSERT_EQUAL_STRING( "Extra", e->desc.name );  // alive until released
  catalogRelease( e );
  TEST_ASSERT_EQUAL_UINT32( before, catalogHash() );
  TEST_ASSERT_FALSE( catalogRemove( "extra" ) );
}

static void expectDescriptorProblem( const char * t_json, const char * t_path ) {

  char *      json = graphEnvJson( t_json );
  node_type_t t    = { .type = "bad", .rev = 1, .descriptor = json };
  problem_t   items[16];
  problems_t  list;
  problemsInit( &list, items, 16 );
  TEST_ASSERT_EQUAL_STRING_MESSAGE( "invalid_driver", errName( catalogAddNative( &t, &list ) ), t_path );
  bool found = false;
  for ( uint16_t k = 0; k < list.count; ++k ) {

    found |= 0 == strcmp( items[k].path, t_path ) && 0 == strcmp( items[k].rule, "descriptor" );
  }
  if ( !found ) {

    char msg[512];  // room for every field at its longest, so GCC sees no truncation
    snprintf( msg, sizeof msg, "expected a problem at %s, first: %s %s", t_path, list.count ? items[0].path : "-",
              list.count ? items[0].msg : "-" );
    TEST_FAIL_MESSAGE( msg );
  }
  memFree( json );
  TEST_ASSERT_NULL( catalogFind( "bad" ) );
}

#define PORT( t_extra ) "{'name':'B','category':'math','summary':'s','inputs':[{'id':'in','name':'In','type':'num'" t_extra "}]}"

static void test_descriptor_errors( void ) {

  expectDescriptorProblem( "{'name':'B','category':'nope','summary':'s'}", "/category" );
  expectDescriptorProblem( "{'name':'','category':'math','summary':'s'}", "/name" );
  expectDescriptorProblem( "{'name':'B','category':'math'}", "/summary" );
  expectDescriptorProblem( "{'name':'B','category':'math','summary':'s','inputs':{}}", "/inputs" );
  expectDescriptorProblem( PORT( ",'unit':'furlong'" ), "/inputs/0/unit" );
  expectDescriptorProblem( PORT( ",'default':'x'" ), "/inputs/0/default" );
  expectDescriptorProblem( PORT( ",'param':'missing'" ), "/inputs/0/param" );
  expectDescriptorProblem( PORT( ",'pulse':true" ), "/inputs/0/pulse" );
  expectDescriptorProblem( PORT( ",'decimals':7" ), "/inputs/0/decimals" );
  expectDescriptorProblem( PORT( ",'range':[5,1]" ), "/inputs/0/range" );
  expectDescriptorProblem( "{'name':'B','category':'math','summary':'s','inputs':[{'id':'In','name':'In','type':'num'}]}",
                           "/inputs/0/id" );
  expectDescriptorProblem( "{'name':'B','category':'math','summary':'s','inputs':[{'id':'x','name':'X','type':'int'}]}",
                           "/inputs/0/type" );
  expectDescriptorProblem( "{'name':'B','category':'math','summary':'s','inputs':[{'id':'x','name':'X','type':'num'}],"
                           "'outputs':[{'id':'x','name':'X','type':'num'}]}",
                           "/outputs" );
  expectDescriptorProblem( "{'name':'B','category':'math','summary':'s','params':[{'id':'p','name':'P','type':'enum'}]}",
                           "/params/0/options" );
  expectDescriptorProblem( "{'name':'B','category':'math','summary':'s','params':[{'id':'p','name':'P','type':'num',"
                           "'default':20,'min':0,'max':10}]}",
                           "/params/0/default" );
  expectDescriptorProblem( "{'name':'B','category':'math','summary':'s','params':[{'id':'p','name':'P','type':'text',"
                           "'max_len':40}]}",
                           "/params/0/max_len" );
  expectDescriptorProblem( "{'name':'B','category':'math','summary':'s','params':[{'id':'p','name':'P','type':'num',"
                           "'show_if':{'param':'p','is':1}}]}",
                           "/params/0/show_if" );
  expectDescriptorProblem( "{'name':'B','category':'math','summary':'s','params':[{'id':'p','name':'P','type':'num'}],"
                           "'resources':['thing:{p}']}",
                           "/resources/0" );  // a resource parameter must be structural
  expectDescriptorProblem( "{'name':'B','category':'math','summary':'s','params':[{'id':'p','name':'P','type':'enum',"
                           "'options':[{'v':'a','label':'A'},{'v':'a','label':'A'}]}]}",
                           "/params/0/options/1" );
  node_type_t broken = { .type = "bad", .rev = 1, .descriptor = "{ not json" };
  TEST_ASSERT_EQUAL_STRING( "invalid_driver", errName( catalogAddNative( &broken, NULL ) ) );
  expectDescriptorProblem( "{'name':'B','category':'math','summary':'s','breaks_loops':1}", "/breaks_loops" );
}

#define GROUP( t_ports ) "{'name':'B','category':'math','summary':'s','inputs':[" t_ports "]}"
#define G_IN( t_id, t_type, t_group ) "{'id':'" t_id "','name':'X','type':'" t_type "','group':'" t_group "'}"

// Collecting inputs (PLAN §9.6): 2 to 8 consecutive inputs of one type share a group name; outputs are never grouped.
static void test_descriptor_groups( void ) {

  expectDescriptorProblem( GROUP( G_IN( "a", "num", "V" ) ), "/inputs/1/group" );  // one input is no group
  expectDescriptorProblem( GROUP( G_IN( "a", "num", "V" ) "," G_IN( "b", "bool", "V" ) ), "/inputs/1/group" );
  expectDescriptorProblem( GROUP( G_IN( "a", "num", "V" ) "," G_IN( "b", "num", "V" ) ",{'id':'c','name':'C','type':'num'},"
                                  G_IN( "d", "num", "V" ) "," G_IN( "e", "num", "V" ) ),
                           "/inputs/3/group" );  // not consecutive
  expectDescriptorProblem( GROUP( G_IN( "a", "num", "" ) "," G_IN( "b", "num", "" ) ), "/inputs/0/group" );
  expectDescriptorProblem( GROUP( G_IN( "a", "num", "V" ) "," G_IN( "b", "num", "V" ) "," G_IN( "c", "num", "V" ) ","
                                  G_IN( "d", "num", "V" ) "," G_IN( "e", "num", "V" ) "," G_IN( "f", "num", "V" ) ","
                                  G_IN( "g", "num", "V" ) "," G_IN( "h", "num", "V" ) "," G_IN( "i", "num", "V" ) ),
                           "/inputs/9/group" );  // nine
  expectDescriptorProblem( "{'name':'B','category':'math','summary':'s','outputs':[{'id':'o','name':'O','type':'num','group':'V'}]}",
                           "/outputs/0/group" );
  TEST_ASSERT_EQUAL_STRING( "ok", errName( catalogAddNative( &(node_type_t){ .type = "grouped", .rev = 1,
    .descriptor = "{\"name\":\"G\",\"category\":\"math\",\"summary\":\"s\",\"inputs\":["
                  "{\"id\":\"a\",\"name\":\"A\",\"type\":\"num\",\"group\":\"V\"},"
                  "{\"id\":\"b\",\"name\":\"B\",\"type\":\"num\",\"group\":\"V\"},"
                  "{\"id\":\"c\",\"name\":\"C\",\"type\":\"bool\",\"group\":\"W\"},"
                  "{\"id\":\"d\",\"name\":\"D\",\"type\":\"bool\",\"group\":\"W\"}]}" }, NULL ) ) );
  TEST_ASSERT_TRUE( catalogRemove( "grouped" ) );
}

// A node type declares breaks_loops exactly when it runs a post step (a unit delay): the app's loop check reads the flag,
// the device's validation the post step (PLAN §4.6).
static void test_breaks_loops_matches_post( void ) {

  for ( uint16_t k = 0; k < catalogCount(); ++k ) {

    const catalog_entry_t * e = catalogAt( k );
    TEST_ASSERT_EQUAL_MESSAGE( NULL != e->vt->post, jsonBool( e->json, "breaks_loops", false ), e->type );
  }
}

// ---------------------------------------------------------------- parameter values

static const char kParamsDescriptor[] = CZ_JSON( {
  "name": "Params",
  "category": "math",
  "summary": "All parameter types",
  "inputs": [ { "id": "a", "name": "A", "type": "num" }, { "id": "on", "name": "On", "type": "bool" } ],
  "params": [
    { "id": "n", "name": "N", "type": "num", "default": 5, "min": 0, "max": 10 },
    { "id": "e", "name": "E", "type": "enum", "options": [ { "v": "a", "label": "A" }, { "v": "b", "label": "B" } ] },
    { "id": "ch", "name": "Ch", "type": "enum", "default": -1,
      "options": [ { "v": -1, "label": "None" }, { "v": 0, "label": "0" }, { "v": 1, "label": "1" } ] },
    { "id": "c", "name": "C", "type": "color", "default": "#FF5A00" },
    { "id": "t", "name": "T", "type": "text", "default": "", "max_len": 8 },
    { "id": "l", "name": "L", "type": "num_list", "default": [ 1, 2 ] },
    { "id": "ad", "name": "Address", "type": "addr",
      "options": [ { "v": "0x44", "label": "0x44" }, { "v": "0x45", "label": "0x45" } ] },
    { "id": "x", "name": "X", "type": "expr", "default": "a" },
    { "id": "b", "name": "B", "type": "bool", "default": true }
  ]
} );

static const node_type_t kParams = { .type = "params", .rev = 1, .descriptor = kParamsDescriptor };

static bool parse( const param_desc_t * t_d, const char * t_json, param_val_t * t_v, char * t_why ) {

  char *  text = graphEnvJson( t_json );
  cJSON * j    = jsonParse( text, strlen( text ) );
  bool    ok   = paramParse( t_d, j, t_v, t_why, 64 );
  cJSON_Delete( j );
  memFree( text );
  return ok;
}

static void expectJson( const param_desc_t * t_d, const param_val_t * t_v, const char * t_expect ) {

  cJSON * j    = paramToJson( t_d, t_v );
  char *  text = jsonPrint( j );
  char *  exp  = graphEnvJson( t_expect );
  TEST_ASSERT_EQUAL_STRING( exp, text );
  memFree( exp );
  memFree( text );
  cJSON_Delete( j );
}

static void test_param_types( void ) {

  TEST_ASSERT_EQUAL_STRING( "ok", errName( catalogAddNative( &kParams, NULL ) ) );
  const node_desc_t *  d = &catalogFind( "params" )->desc;
  param_set_t          set;
  char                 why[64];
  const param_desc_t * p = d->params;
  paramSetInit( &set, d );
  param_val_t * v = set.v;
  TEST_ASSERT_TRUE( parse( &p[0], "7", &v[0], why ) );
  TEST_ASSERT_FALSE( parse( &p[0], "11", &v[0], why ) );
  TEST_ASSERT_EQUAL_STRING( "must be between 0 and 10", why );
  TEST_ASSERT_FALSE( parse( &p[0], "'7'", &v[0], why ) );
  TEST_ASSERT_TRUE( parse( &p[1], "'b'", &v[1], why ) );
  TEST_ASSERT_EQUAL_STRING( "b", v[1].str );
  TEST_ASSERT_EQUAL_FLOAT( 1, v[1].num );
  TEST_ASSERT_FALSE( parse( &p[1], "'z'", &v[1], why ) );
  TEST_ASSERT_TRUE( paramDefault( &p[1], &v[1] ) );  // no default: the first option
  TEST_ASSERT_EQUAL_STRING( "a", v[1].str );
  TEST_ASSERT_TRUE( parse( &p[2], "-1", &v[2], why ) );
  TEST_ASSERT_EQUAL_FLOAT( -1, v[2].num );
  expectJson( &p[2], &v[2], "-1" );
  // values are floats: beyond their range is refused, not turned into infinity (or an undefined cast)
  TEST_ASSERT_TRUE( parse( &p[5], "[3e38,-3e38]", &v[5], why ) );
  TEST_ASSERT_FALSE( parse( &p[5], "[1,1e300]", &v[5], why ) );
  TEST_ASSERT_EQUAL_STRING( "must be a finite number", why );
  TEST_ASSERT_FALSE( parse( &p[5], "[-1e39]", &v[5], why ) );
  TEST_ASSERT_FALSE( parse( &p[0], "1e300", &v[0], why ) );
  TEST_ASSERT_FALSE( parse( &p[6], "1e300", &v[6], why ) );
  TEST_ASSERT_FALSE( parse( &p[6], "-1e300", &v[6], why ) );
  TEST_ASSERT_TRUE( parse( &p[3], "'#00ff00'", &v[3], why ) );
  expectJson( &p[3], &v[3], "'#00FF00'" );
  TEST_ASSERT_FALSE( parse( &p[3], "'red'", &v[3], why ) );
  TEST_ASSERT_TRUE( parse( &p[4], "'21 °C'", &v[4], why ) );  // ° is one character
  TEST_ASSERT_EQUAL_STRING( "21 \x7F" "C", v[4].str );
  expectJson( &p[4], &v[4], "'21 °C'" );
  TEST_ASSERT_FALSE( parse( &p[4], "'123456789'", &v[4], why ) );
  TEST_ASSERT_TRUE( parse( &p[5], "[1,2.5,3]", &v[5], why ) );
  expectJson( &p[5], &v[5], "[1,2.5,3]" );
  TEST_ASSERT_FALSE( parse( &p[5], "[]", &v[5], why ) );
  TEST_ASSERT_FALSE( parse( &p[5], "[1,2,3,4,5,6,7,8,9]", &v[5], why ) );
  TEST_ASSERT_FALSE( parse( &p[5], "['a']", &v[5], why ) );
  TEST_ASSERT_TRUE( parse( &p[6], "'0x44'", &v[6], why ) );
  TEST_ASSERT_TRUE( parse( &p[6], "'68'", &v[6], why ) );  // decimal, as in the app
  TEST_ASSERT_TRUE( parse( &p[6], "69", &v[6], why ) );
  expectJson( &p[6], &v[6], "'0x45'" );
  TEST_ASSERT_FALSE( parse( &p[6], "'0x46'", &v[6], why ) );
  TEST_ASSERT_FALSE( parse( &p[6], "'zz'", &v[6], why ) );
  TEST_ASSERT_TRUE( parse( &p[8], "false", &v[8], why ) );
  expectJson( &p[8], &v[8], "false" );
  TEST_ASSERT_FALSE( parse( &p[8], "0", &v[8], why ) );
}

static void test_param_expressions_and_ports( void ) {

  TEST_ASSERT_EQUAL_STRING( "ok", errName( catalogAddNative( &kParams, NULL ) ) );
  const node_desc_t * d = &catalogFind( "params" )->desc;
  uint8_t             code[kExprMaxCode];
  size_t              used;
  expr_error_t        err;
  TEST_ASSERT_EQUAL_STRING( "ok", errName( paramCheckExpr( d, "a * 2 + (on ? 1 : 0)", code, sizeof code, &used, &err ) ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", errName( paramCheckExpr( d, "a + speed", code, sizeof code, &used, &err ) ) );
  TEST_ASSERT_EQUAL_UINT16( 5, err.col );
  TEST_ASSERT_TRUE( paramFitsPort( &d->params[0], VAL_NUM ) );
  TEST_ASSERT_FALSE( paramFitsPort( &d->params[0], VAL_BOOL ) );
  TEST_ASSERT_TRUE( paramFitsPort( &d->params[3], VAL_COLOR ) );
  param_val_t v = { .num = 1 };
  TEST_ASSERT_TRUE( paramAsValue( &v, VAL_BOOL ).b );
  TEST_ASSERT_EQUAL_STRING( "num_list", paramTypeName( PT_NUM_LIST ) );
}

// ---------------------------------------------------------------- configurations

static config_t * parseText( const char * t_json, problems_t * t_list ) {

  char *     text = graphEnvJson( t_json );
  config_t * cfg  = configParse( text, strlen( text ), t_list );
  memFree( text );
  return cfg;
}

// Parses (expecting a model) and returns whether a problem with t_rule was reported.
static bool formatProblem( const char * t_json, const char * t_rule ) {

  problem_t  items[16];
  problems_t list;
  problemsInit( &list, items, 16 );
  config_t * cfg = parseText( t_json, &list );
  configFree( cfg );
  return problemsHasRule( &list, t_rule );
}

static void test_config_format_rules( void ) {

  char big[kMaxConfigBytes + 64];
  memset( big, ' ', sizeof big - 1 );
  big[0]              = '{';
  big[sizeof big - 2] = '}';
  big[sizeof big - 1] = 0;
  problem_t  items[4];
  problems_t list;
  problemsInit( &list, items, 4 );
  TEST_ASSERT_NULL( configParse( big, strlen( big ), &list ) );
  TEST_ASSERT_TRUE( problemsHasRule( &list, "format" ) );
  TEST_ASSERT_NULL( parseText( "{ nope", &list ) );
  TEST_ASSERT_NULL( parseText( "[1,2]", &list ) );
  TEST_ASSERT_TRUE( formatProblem( "{'caznic':2,'id':'t','name':'T','nodes':[],'links':[]}", "format" ) );
  TEST_ASSERT_TRUE( formatProblem( "{'caznic':1,'id':'T_1','name':'T','nodes':[],'links':[]}", "format" ) );
  TEST_ASSERT_TRUE( formatProblem( "{'caznic':1,'id':'t','name':'','nodes':[],'links':[]}", "format" ) );
  TEST_ASSERT_TRUE( formatProblem( "{'caznic':1,'id':'t','name':'12345678901234567890123456789012345678901','nodes':[],'links':[]}",
                                   "format" ) );
  TEST_ASSERT_FALSE( formatProblem( "{'caznic':1,'id':'t','name':'°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°°','nodes':[],'links':[]}",
                                    "format" ) );  // 40 characters, 80 bytes
  TEST_ASSERT_TRUE( formatProblem( "{'caznic':1,'id':'t','name':'T','links':[]}", "format" ) );
  TEST_ASSERT_TRUE( formatProblem( "{'caznic':1,'id':'t','name':'T','nodes':[]}", "format" ) );
  TEST_ASSERT_TRUE( formatProblem( "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'a','type':'not'},{'id':'a','type':'not'}],'links':[]}",
                                   "format" ) );
  TEST_ASSERT_TRUE( formatProblem( "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'a'}],'links':[]}", "format" ) );
  TEST_ASSERT_TRUE( formatProblem( "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'a','type':'not','params':[]}],'links':[]}",
                                   "format" ) );
  TEST_ASSERT_TRUE( formatProblem( "{'caznic':1,'id':'t','name':'T','i2c':{'mux':'0x50'},'nodes':[],'links':[]}", "format" ) );
  TEST_ASSERT_TRUE( formatProblem( "{'caznic':1,'id':'t','name':'T','i2c':{'speed':5},'nodes':[],'links':[]}", "format" ) );
  TEST_ASSERT_TRUE( formatProblem( "{'caznic':1,'id':'t','name':'T','nodes':[],'links':[],'settings':[{'node':'a'}]}",
                                   "format" ) );
  TEST_ASSERT_TRUE( formatProblem( "{'caznic':1,'id':'t','name':'T','nodes':[],'links':[],'menu':'oled'}", "format" ) );
  TEST_ASSERT_TRUE( formatProblem( "{'caznic':1,'id':'t','name':'T','nodes':[],'links':[],'menu':{'display':3}}", "format" ) );
  TEST_ASSERT_TRUE( formatProblem( "{'caznic':1,'id':'t','name':'T','nodes':[],'links':[],'menu':true}", "format" ) );
  // The device menu: on with the first display unless the document says otherwise.
  config_t * cfg = parseText( "{'caznic':1,'id':'t','name':'T','nodes':[],'links':[]}", &list );
  TEST_ASSERT_TRUE( cfg->menuOn );
  TEST_ASSERT_NULL( cfg->menuDisplay );
  configFree( cfg );
  cfg = parseText( "{'caznic':1,'id':'t','name':'T','nodes':[],'links':[],'menu':false}", &list );
  TEST_ASSERT_FALSE( cfg->menuOn );
  configFree( cfg );
  cfg = parseText( "{'caznic':1,'id':'t','name':'T','nodes':[],'links':[],'menu':{'display':'oled'}}", &list );
  TEST_ASSERT_TRUE( cfg->menuOn );
  TEST_ASSERT_EQUAL_STRING( "oled", cfg->menuDisplay );
  configFree( cfg );
}

static void test_config_model( void ) {

  problem_t  items[8];
  problems_t list;
  problemsInit( &list, items, 8 );
  char json[600];
  snprintf( json, sizeof json, "%s%s", kHead,
            "'note':'n','i2c':{'mux':'0x70','speed':100000},'extra':{'kept':true},"
            "'nodes':[{'id':'c','type':'const_num','ui':{'x':3,'y':4,'label':'L'}},{'id':'m','type':'math'},"
            "{'id':'u','type':'unknown_thing'}],"
            "'links':[['c.out','m.a'],['c.nope','m.b'],['broken','m.a'],['c.out','u.in']],"
            "'settings':[{'node':'c','param':'value','label':'Value'}]}" );
  config_t * cfg = parseText( json, &list );
  TEST_ASSERT_NOT_NULL( cfg );
  TEST_ASSERT_EQUAL_UINT16( 0, list.count );
  TEST_ASSERT_EQUAL_INT16( 0x70, cfg->mux );
  TEST_ASSERT_EQUAL_UINT32( 100000, cfg->i2cSpeed );
  TEST_ASSERT_EQUAL_UINT16( 3, cfg->nodeCount );
  TEST_ASSERT_NULL( cfg->nodes[2].entry );
  TEST_ASSERT_EQUAL_INT( 1, configFindNode( cfg, "m" ) );
  const cfg_link_t * l = cfg->links;
  TEST_ASSERT_TRUE( l[0].wellFormed );
  TEST_ASSERT_EQUAL_INT16( 0, l[0].from );
  TEST_ASSERT_EQUAL_INT16( 0, l[0].fromOut );
  TEST_ASSERT_EQUAL_INT16( 1, l[0].to );
  TEST_ASSERT_EQUAL_INT16( 0, l[0].toIn );
  TEST_ASSERT_EQUAL_INT16( -1, l[1].fromOut );
  TEST_ASSERT_FALSE( l[2].wellFormed );
  TEST_ASSERT_EQUAL_INT16( 2, l[3].to );
  TEST_ASSERT_EQUAL_INT16( -1, l[3].toIn );  // unknown type: unresolved
  TEST_ASSERT_EQUAL_STRING( "Value", cfg->settings[0].label );
  // The document survives as is, plus parameter changes.
  cJSON * value = cJSON_CreateNumber( 9 );
  configSetParam( cfg, 1, "b", value );
  cJSON_Delete( value );
  char * text = configPrint( cfg );
  TEST_ASSERT_NOT_NULL( strstr( text, "\"extra\":{\"kept\":true}" ) );
  TEST_ASSERT_NOT_NULL( strstr( text, "\"ui\":{\"x\":3,\"y\":4,\"label\":\"L\"}" ) );
  TEST_ASSERT_NOT_NULL( strstr( text, "{\"id\":\"m\",\"type\":\"math\",\"params\":{\"b\":9}}" ) );
  config_t * copy = configClone( cfg );
  char *     again = configPrint( copy );
  TEST_ASSERT_EQUAL_STRING( text, again );
  memFree( again );
  memFree( text );
  configFree( copy );
  configFree( cfg );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_native_catalog_shape );
  RUN_TEST( test_catalog_hash_and_lifecycle );
  RUN_TEST( test_descriptor_errors );
  RUN_TEST( test_descriptor_groups );
  RUN_TEST( test_breaks_loops_matches_post );
  RUN_TEST( test_param_types );
  RUN_TEST( test_param_expressions_and_ports );
  RUN_TEST( test_config_format_rules );
  RUN_TEST( test_config_model );
  return UNITY_END();
}
