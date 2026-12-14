// test_drivers_bundled.c – The driver files shipped in drivers/ (PLAN §5.2, §5.7): each loads with the device
// loader and passes its test vectors; each runs as a node against a replay of its first vector and produces the
// expected outputs; the registry handles install, version precedence, force, removal and in-use protection.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "base/json.h"
#include "base/mem.h"
#include "caznic/limits.h"
#include "driver/drv_load.h"
#include "driver/drv_registry.h"
#include "driver/drv_vectors.h"
#include "embedded_assets.h"
#include "fake_i2c.h"
#include "fake_j40.h"
#include "graph/catalog.h"
#include "graph/iosched.h"
#include "graph/runtime.h"
#include "graph_env.h"
#include "hal_host.h"
#include "services/i2cbus.h"
#include "services/spibus.h"
#include "services/uartport.h"
#include "test_env.h"
#include "unity.h"

static problem_t  s_items[16];
static problems_t s_problems;

void setUp( void ) {

  graphEnvSetUp();
  halHostBoard()->rails[RAIL_3V3_EXT] = true;
  fakeI2cReset();
  i2cbusInit();
  spibusInit();
  uartportInit();
  ioschedReset();
  drvRegistryInit();
  problemsInit( &s_problems, s_items, 16 );
}

void tearDown( void ) {

  halHostSetI2c( NULL );
  halHostSetSpi( NULL );
  halHostSetUart( NULL );
  graphEnvTearDown();
  drvRegistryInit();
}

static void test_every_bundled_driver_passes_its_vectors( void ) {

  static const char * const kExpected[] = { "icm20948",       "lps33hw",          "max31855",       "mhz19",
                                            "modbus_relay4",  "mpr121",           "pca9685_servo",  "pcf8574",
                                            "seesaw_encoder", "seesaw_neoslider", "sh1107_128x128", "sht40",
                                            "ssd1306_128x32", "ssd1306_128x64",   "ssd1306_spi_128x64", "st25dv16k",
                                            "st7735_160x128", "veml7700",         "vl6180x" };
  TEST_ASSERT_EQUAL_size_t( 19, g_embeddedDriverCount );
  for ( size_t k = 0; k < g_embeddedDriverCount; ++k ) {

    const core_file_t * f = &g_embeddedDrivers[k];
    drv_model_t *       m = NULL;
    char                msg[200];
    problemsClear( &s_problems );
    err_t err = drvLoad( f->text, f->len, true, &m, &s_problems );
    snprintf( msg, sizeof msg, "%s: %s %s", f->name, s_problems.count ? s_items[0].path : "", s_problems.count ? s_items[0].msg : "" );
    TEST_ASSERT_EQUAL_MESSAGE( ERR_OK, err, msg );
    char file[40];
    snprintf( file, sizeof file, "%s.json", kExpected[k] );
    TEST_ASSERT_EQUAL_STRING( file, f->name );
    TEST_ASSERT_EQUAL_STRING( kExpected[k], m->id );
    drv_vector_result_t res[16];
    int                 count = 0;
    int                 fails = drvVectorsRun( m, res, 16, &count );
    TEST_ASSERT_TRUE_MESSAGE( count >= 1, f->name );
    for ( int v = 0; v < count && v < 16; ++v ) {

      snprintf( msg, sizeof msg, "%s / %s: %s", f->name, res[v].name, res[v].msg );
      TEST_ASSERT_TRUE_MESSAGE( res[v].pass, msg );
    }
    TEST_ASSERT_EQUAL_INT( 0, fails );
    // the first vector replays init, so the simulator can stand in for the device
    TEST_ASSERT_NOT_NULL_MESSAGE( cJSON_GetObjectItem( cJSON_GetArrayItem( m->tests, 0 ), "init" ), f->name );
    drvModelFree( m );
  }
}

static void test_vectors_catch_mistakes( void ) {

  static const char kDrv[] =
    "{'driver':1,'id':'tt','version':'1.0.0','name':'T','summary':'S','category':'sensor','i2c':{'addr':['0x44']},"
    "'params':[{'id':'k','name':'K','type':'num','default':2}],'inputs':[{'id':'c','name':'C','type':'num','default':0}],"
    "'outputs':[{'id':'o','name':'O','type':'num'},{'id':'b','name':'B','type':'bool'}],"
    "'init':[{'w':'01'}],'poll':{'every_ms':10,'ops':[{'w':'10','r':2,'to':'d'},{'set':{'o':'u8(d,0) * k','b':'u8(d,1)'}}]},"
    "'write':{'ops':[{'w':'20 {c}'}]},"
    "'tests':[{'name':'ok','init':['w 01'],'poll':['w 10','r 05 01'],'expect':{'o':10,'b':true}},"
    "{'name':'param','params':{'k':3},'poll':['w ?\?','r 05 00'],'expect':{'o':[15,0],'b':false}},"
    "{'name':'wrong write','init':['w 02'],'expect':{}},"
    "{'name':'missing read','poll':['w 10'],'expect':{}},"
    "{'name':'left over','init':['w 01','w 02'],'expect':{}},"
    "{'name':'short read','poll':['w 10','r 05'],'expect':{}},"
    "{'name':'wrong value','poll':['w 10','r 05 01'],'expect':{'o':[11,0.5]}},"
    "{'name':'not null','poll':['w 10','r 05 01'],'expect':{'o':null}},"
    "{'name':'unknown output','poll':['w 10','r 05 01'],'expect':{'zz':1}},"
    "{'name':'unknown param','params':{'zz':1},'expect':{}},"
    "{'name':'bad param','params':{'k':'x'},'expect':{}},"
    "{'name':'input','inputs':{'c':7},'write':['w 20 07'],'expect':{}},"
    "{'name':'aux line for main','init':['w@0C 01'],'expect':{}}]}";
  static const bool kPass[] = { true, true, false, false, false, false, false, false, false, false, false, true, false };
  char *        text = graphEnvJson( kDrv );
  drv_model_t * m    = NULL;
  TEST_ASSERT_EQUAL( ERR_OK, drvLoad( text, strlen( text ), true, &m, &s_problems ) );
  memFree( text );
  drv_vector_result_t res[16];
  int                 count = 0;
  int                 fails = drvVectorsRun( m, res, 16, &count );
  TEST_ASSERT_EQUAL_INT( 13, count );
  TEST_ASSERT_EQUAL_INT( 10, fails );
  for ( int k = 0; k < count; ++k ) {

    char msg[200];
    snprintf( msg, sizeof msg, "%s: %s", res[k].name, res[k].msg );
    TEST_ASSERT_EQUAL_MESSAGE( kPass[k], res[k].pass, msg );
  }
  TEST_ASSERT_EQUAL_STRING( "init: line 1: expected \"w 02\", driver wrote 01", res[2].msg );
  TEST_ASSERT_EQUAL_STRING( "poll: line 2: transcript ended, driver reads", res[3].msg );
  TEST_ASSERT_EQUAL_STRING( "init: line 2 \"w 02\" was not used", res[4].msg );
  TEST_ASSERT_EQUAL_STRING( "o is 10, expected [11,0.5]", res[6].msg );
  drvModelFree( m );
}

// ---------------------------------------------------------------- replay as a node

typedef struct {
  fake_replay_t main;
  fake_replay_t aux[kDrvMaxAux];
} replay_set_t;

static void expectOutput( const char * t_drv, const char * t_node, const cJSON * t_exp ) {

  char port[48], msg[120];
  snprintf( port, sizeof port, "%s.%s", t_node, t_exp->string );
  value_t v = graphEnvValue( port );
  snprintf( msg, sizeof msg, "%s: %s", t_drv, port );
  if ( cJSON_IsNull( t_exp ) ) {

    TEST_ASSERT_FALSE_MESSAGE( v.valid, msg );
  }
  else if ( cJSON_IsBool( t_exp ) ) {

    TEST_ASSERT_TRUE_MESSAGE( v.valid && v.b == cJSON_IsTrue( t_exp ), msg );
  }
  else {

    const cJSON * want = cJSON_IsArray( t_exp ) ? cJSON_GetArrayItem( t_exp, 0 ) : t_exp;
    const cJSON * tol  = cJSON_IsArray( t_exp ) ? cJSON_GetArrayItem( t_exp, 1 ) : NULL;
    TEST_ASSERT_TRUE_MESSAGE( v.valid, msg );
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE( (float)( tol ? tol->valuedouble : 0 ) + 1e-3f * fmaxf( 1.0f, fabsf( (float)want->valuedouble ) ),
                                      (float)want->valuedouble, v.num, msg );
  }
}

static void runMs( uint32_t t_ms ) {

  for ( uint32_t t = 0; t < t_ms; t += 10 ) {

    graphEnvTicks( 1 );
    ioschedStep();
    halHostAdvanceUs( 10000 );
  }
}

static void test_bundled_drivers_run_as_nodes_against_their_replay( void ) {

  TEST_ASSERT_EQUAL_INT( 0, drvRegistryLoadBundled( g_embeddedDrivers, g_embeddedDriverCount, &s_problems ) );
  for ( size_t k = 0; k < g_embeddedDriverCount; ++k ) {

    drv_model_t * m = NULL;
    TEST_ASSERT_EQUAL( ERR_OK, drvLoad( g_embeddedDrivers[k].text, g_embeddedDrivers[k].len, true, &m, NULL ) );
    static replay_set_t r;
    const cJSON *       vec = cJSON_GetArrayItem( m->tests, 0 );
    fakeI2cReset();
    fakeJ40Reset();
    fakeReplayInit( &r.main, vec, -1 );
    if ( DRV_BUS_SPI == m->bus ) fakeJ40SetSpi( m->spi.dc ? 0 : m->spi.cs, &r.main );  // J40 modules: SPI or the UART
    else if ( DRV_BUS_UART == m->bus ) fakeJ40SetUart( &r.main );
    else TEST_ASSERT_TRUE( fakeI2cAdd( -1, m->addrs[0], fakeReplayXfer, &r.main ) );
    for ( uint8_t a = 0; a < m->auxCount; ++a ) {

      fakeReplayInit( &r.aux[a], vec, m->aux[a] );
      TEST_ASSERT_TRUE( fakeI2cAdd( -1, m->aux[a], fakeReplayXfer, &r.aux[a] ) );
    }
    char cfg[200];
    snprintf( cfg, sizeof cfg, "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'n','type':'drv:%s'}],'links':[]}", m->id );
    graphEnvLoad( cfg );
    runMs( 300 + m->pollEveryMs );
    const graph_t *    g = runtimeGraph();
    const node_ctx_t * n = &g->nodes[0];
    char               msg[160];
    snprintf( msg, sizeof msg, "%s: state %s, %s %s %s", m->id, nodeStateName( (node_state_t)n->status ), n->err.op,
              n->err.code, n->err.msg );
    TEST_ASSERT_EQUAL_UINT8_MESSAGE( NODE_OK, n->status, msg );
    const cJSON * it;
    cJSON_ArrayForEach( it, cJSON_GetObjectItem( vec, "expect" ) ) {

      expectOutput( m->id, "n", it );
    }
    graphEnvLoad( "{'caznic':1,'id':'t','name':'T','nodes':[],'links':[]}" );
    runMs( 30 );
    drvModelFree( m );
  }
}

// ---------------------------------------------------------------- registry

static char * driverText( const char * t_version, const char * t_name ) {

  char json[400];
  snprintf( json, sizeof json,
            "{'driver':1,'id':'sht40','version':'%s','name':'%s','summary':'S','category':'sensor','i2c':{'addr':['0x44']},"
            "'outputs':[{'id':'t','name':'T','type':'num'}],'init':[]}",
            t_version, t_name );
  return graphEnvJson( json );
}

// Version of a bundled driver as its file says, so drivers can be bumped without touching this test.
static const char * fileVersion( const char * t_id ) {

  static char version[16];
  version[0] = 0;
  for ( size_t k = 0; k < g_embeddedDriverCount; ++k ) {

    cJSON * root = jsonParse( g_embeddedDrivers[k].text, g_embeddedDrivers[k].len );
    if ( 0 == strcmp( jsonStr( root, "id", "" ), t_id ) ) {

      strCopy( version, sizeof version, jsonStr( root, "version", "" ) );
    }
    cJSON_Delete( root );
  }
  TEST_ASSERT_NOT_EQUAL( 0, version[0] );
  return version;
}

static err_t installText( const char * t_version, const char * t_name, bool t_force, drv_install_t * t_out ) {

  char * text = driverText( t_version, t_name );
  problemsClear( &s_problems );
  err_t err = drvRegistryInstall( text, strlen( text ), t_force, t_out, &s_problems );
  memFree( text );
  return err;
}

static void test_registry_precedence_and_removal( void ) {

  drv_install_t res;
  char          bundled[16];
  strCopy( bundled, sizeof bundled, fileVersion( "sht40" ) );
  TEST_ASSERT_EQUAL_INT( 0, drvRegistryLoadBundled( g_embeddedDrivers, g_embeddedDriverCount, &s_problems ) );
  TEST_ASSERT_EQUAL_size_t( 19, drvRegistryCount() );
  const drv_record_t * r = drvRegistryFind( "sht40" );
  TEST_ASSERT_NOT_NULL( r );
  TEST_ASSERT_EQUAL_UINT8( DRV_SRC_BUNDLED, r->source );
  TEST_ASSERT_EQUAL_STRING( bundled, r->bundledVersion );
  TEST_ASSERT_NOT_NULL( catalogFind( "drv:sht40" ) );
  TEST_ASSERT_EQUAL_STRING( "sht40", drvRegistryModel( "sht40" )->id );
  TEST_ASSERT_EQUAL_STRING( "icm20948", drvRegistryAt( 0 )->id );
  TEST_ASSERT_NULL( drvRegistryAt( 99 ) );
  // equal or lower versions are refused unless forced
  TEST_ASSERT_EQUAL( ERR_EXISTS, installText( bundled, "Mine", false, &res ) );
  TEST_ASSERT_EQUAL( ERR_EXISTS, installText( "0.0.1", "Mine", false, &res ) );
  TEST_ASSERT_EQUAL( ERR_OK, installText( "90.0.0", "Mine", false, &res ) );
  TEST_ASSERT_TRUE( res.replaced );
  TEST_ASSERT_EQUAL_STRING( "90.0.0", res.version );
  TEST_ASSERT_EQUAL_STRING( "Mine", jsonStr( catalogFind( "drv:sht40" )->json, "name", "" ) );
  TEST_ASSERT_EQUAL_UINT8( DRV_SRC_INSTALLED, drvRegistryFind( "sht40" )->source );
  TEST_ASSERT_EQUAL_STRING( bundled, drvRegistryFind( "sht40" )->bundledVersion );
  TEST_ASSERT_EQUAL( ERR_OK, installText( "0.0.1", "Older", true, &res ) );
  TEST_ASSERT_EQUAL_STRING( "0.0.1", drvRegistryFind( "sht40" )->version );
  // invalid files are refused with problems
  TEST_ASSERT_EQUAL( ERR_INVALID_DRIVER, installText( "1.x", "Bad", true, &res ) );
  TEST_ASSERT_EQUAL_STRING( "/version", s_items[0].path );
  // in use: a running graph holds the type
  graphEnvLoad( "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'n','type':'drv:sht40'}],'links':[]}" );
  TEST_ASSERT_TRUE( drvRegistryInUse( "sht40" ) );
  TEST_ASSERT_EQUAL( ERR_IN_USE, drvRegistryRemove( "sht40" ) );
  // replacing while in use keeps the running graph on its model until it is swapped out
  TEST_ASSERT_EQUAL( ERR_OK, installText( "91.0.0", "Newest", false, &res ) );
  TEST_ASSERT_EQUAL_STRING( "Older", runtimeGraph()->nodes[0].entry->desc.name );
  graphEnvLoad( "{'caznic':1,'id':'t','name':'T','nodes':[],'links':[]}" );
  ioschedStep();
  graphEnvTicks( 2 );
  TEST_ASSERT_FALSE( drvRegistryInUse( "sht40" ) );
  // removing an installed driver restores the bundled one; bundled drivers cannot be removed
  TEST_ASSERT_EQUAL( ERR_OK, drvRegistryRemove( "sht40" ) );
  TEST_ASSERT_EQUAL_UINT8( DRV_SRC_BUNDLED, drvRegistryFind( "sht40" )->source );
  TEST_ASSERT_EQUAL_STRING( bundled, drvRegistryFind( "sht40" )->version );
  TEST_ASSERT_EQUAL_STRING( "SHT40", jsonStr( catalogFind( "drv:sht40" )->json, "name", "" ) );
  TEST_ASSERT_EQUAL( ERR_REFUSED, drvRegistryRemove( "sht40" ) );
  TEST_ASSERT_EQUAL( ERR_NOT_FOUND, drvRegistryRemove( "nope" ) );
}

// A driver the catalog refuses (here: the catalog is full) gets no registry record, so the registry never lists a
// driver whose node type does not exist.
static void test_driver_the_catalog_refuses_is_not_recorded( void ) {

  static char        names[kMaxCatalogTypes][12];
  static node_type_t fill[kMaxCatalogTypes];
  for ( int k = 0; catalogCount() < kMaxCatalogTypes - 1; ++k ) {

    snprintf( names[k], sizeof names[k], "fill%u", (unsigned)k % 1000u );  // bounded, so GCC sees it fits
    fill[k] = ( node_type_t ){ .type = names[k], .rev = 1, .descriptor = "{\"name\":\"F\",\"category\":\"math\",\"summary\":\"S\"}" };
    TEST_ASSERT_EQUAL_STRING( "ok", errName( catalogAddNative( &fill[k], NULL ) ) );
  }
  const char * ids[] = { "last", "over" };
  err_t        want[] = { ERR_OK, ERR_TOO_LARGE };
  for ( int k = 0; k < 2; ++k ) {

    char          json[256];
    drv_install_t res;
    snprintf( json, sizeof json,
              "{'driver':1,'id':'%s','version':'1.0.0','name':'N','summary':'S','category':'io','i2c':{'addr':['0x20']},'init':[]}",
              ids[k] );
    char * text = graphEnvJson( json );
    TEST_ASSERT_EQUAL_STRING( errName( want[k] ), errName( drvRegistryInstall( text, strlen( text ), false, &res, &s_problems ) ) );
    memFree( text );
  }
  TEST_ASSERT_NOT_NULL( drvRegistryFind( "last" ) );
  TEST_ASSERT_NULL( drvRegistryFind( "over" ) );
  TEST_ASSERT_NULL( catalogFind( "drv:over" ) );
  TEST_ASSERT_EQUAL_size_t( 1, drvRegistryCount() );
}

static void test_registry_new_driver_install_and_remove( void ) {

  drv_install_t res;
  char *        text = graphEnvJson( "{'driver':1,'id':'newdev','version':'0.1.0','name':'New','summary':'S','category':'io',"
                                     "'i2c':{'addr':['0x20']},'init':[]}" );
  TEST_ASSERT_EQUAL( ERR_OK, drvRegistryInstall( text, strlen( text ), false, &res, &s_problems ) );
  memFree( text );
  TEST_ASSERT_FALSE( res.replaced );
  TEST_ASSERT_EQUAL_size_t( 1, drvRegistryCount() );
  uint32_t hash = catalogHash();
  TEST_ASSERT_NOT_NULL( catalogFind( "drv:newdev" ) );
  TEST_ASSERT_EQUAL( ERR_OK, drvRegistryRemove( "newdev" ) );
  TEST_ASSERT_NULL( catalogFind( "drv:newdev" ) );
  TEST_ASSERT_EQUAL_size_t( 0, drvRegistryCount() );
  TEST_ASSERT_NOT_EQUAL( hash, catalogHash() );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_every_bundled_driver_passes_its_vectors );
  RUN_TEST( test_vectors_catch_mistakes );
  RUN_TEST( test_bundled_drivers_run_as_nodes_against_their_replay );
  RUN_TEST( test_registry_precedence_and_removal );
  RUN_TEST( test_registry_new_driver_install_and_remove );
  RUN_TEST( test_driver_the_catalog_refuses_is_not_recorded );
  return UNITY_END();
}
