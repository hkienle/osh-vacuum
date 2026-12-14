// test_code_parity.c – The two back ends of code packages agree (M23 contract §3 C, §4 item 4): every package that
// has a checked-in module and is compiled in natively passes its vectors on both, and a drv.test run gives the same
// outputs and bus traffic on both. Needs the VM (testCodeReady).
#include <stdio.h>
#include <string.h>

#include "base/json.h"
#include "base/mem.h"
#include "driver/drv_codevec.h"
#include "driver/drv_load.h"
#include "driver/drv_native.h"
#include "driver/drv_test.h"
#include "driver/drv_work.h"
#include "fake_i2c.h"
#include "hal_host.h"
#include "services/i2cbus.h"
#include "services/kvstore.h"
#include "test_env.h"
#include "unity.h"

static fake_regs_t s_dev;

void setUp( void ) {

  testEnvBase();
  drvWorkInit( false, false );
  kvstoreInit();
  halHostBoard()->rails[RAIL_3V3_EXT] = true;
  fakeI2cReset();
  i2cbusInit();
}

void tearDown( void ) {

  halHostSetI2c( NULL );
  codeModReset();
  kvstoreInit();
}

typedef struct {
  char *        json;
  size_t        jsonLen;
  char *        wasm;
  size_t        wasmLen;
  drv_model_t * m;
} pkg_t;

static void pkgOpen( pkg_t * t_p, const char * t_dir, const char * t_id ) {

  char path[160];
  snprintf( path, sizeof path, "%s/driver.json", t_dir );
  t_p->json = testReadFile( path, &t_p->jsonLen );
  snprintf( path, sizeof path, "%s/%s.wasm", t_dir, t_id );
  t_p->wasm = testReadFile( path, &t_p->wasmLen );
  problem_t  items[4];
  problems_t p;
  problemsInit( &p, items, 4 );
  TEST_ASSERT_EQUAL_MESSAGE( ERR_OK, drvLoad( t_p->json, t_p->jsonLen, true, &t_p->m, &p ), p.count ? items[0].msg : t_id );
  TEST_ASSERT_NOT_NULL_MESSAGE( drvNativeFind( t_id ), "not compiled in natively (CAZNIC_NATIVE_EXTRA)" );
}

static void pkgClose( pkg_t * t_p ) {

  drvModelFree( t_p->m );
  memFree( t_p->json );
  memFree( t_p->wasm );
}

static void vectorsOn( const pkg_t * t_p, uint8_t t_backend ) {

  drv_vector_result_t res[8];
  int                 count = 0;
  drv_codevec_t       o     = { .backend = t_backend, .wasm = (const uint8_t *)t_p->wasm, .wasmLen = t_p->wasmLen };
  int                 failed = drvCodeVecRun( t_p->m, &o, res, 8, &count );
  char                msg[512];  // room for every field at its longest, so GCC sees no truncation
  snprintf( msg, sizeof msg, "%s on %s: %s", t_p->m->id, DRV_CODE_WASM == t_backend ? "wasm" : "native",
            failed ? res[0].msg : "" );
  for ( int k = 0; k < count && k < 8 && failed; ++k ) {

    if ( !res[k].pass ) {

      snprintf( msg, sizeof msg, "%s on %s: %s: %s", t_p->m->id, DRV_CODE_WASM == t_backend ? "wasm" : "native",
                res[k].name, res[k].msg );
      break;
    }
  }
  TEST_ASSERT_EQUAL_INT_MESSAGE( 0, failed, msg );
  TEST_ASSERT_TRUE( count >= 1 );
}

// drv.test on one back end: the polls' outputs and the trace without timings.
static cJSON * trialOn( const pkg_t * t_p, uint8_t t_backend, const char * t_inputs ) {

  cJSON *         inputs = cJSON_Parse( t_inputs );
  drv_test_args_t a      = { .addr = 0x40, .muxCh = -1, .inputs = inputs, .polls = 3, .trace = true,
                             .wasm = (const uint8_t *)t_p->wasm, .wasmLen = t_p->wasmLen, .backend = t_backend };
  cJSON *         r      = cJSON_CreateObject();
  char            msg[96] = "";
  TEST_ASSERT_EQUAL_MESSAGE( ERR_OK, drvTestRun( t_p->m, &a, r, msg, sizeof msg ), msg );
  cJSON_Delete( inputs );
  cJSON *       out = cJSON_CreateObject();
  cJSON *       polls = cJSON_AddArrayToObject( out, "polls" );
  const cJSON * it;
  cJSON_ArrayForEach( it, jsonGet( r, "polls" ) ) {

    cJSON_AddItemToArray( polls, cJSON_Duplicate( jsonGet( it, "outputs" ), true ) );
  }
  cJSON * trace = cJSON_AddArrayToObject( out, "trace" );
  cJSON_ArrayForEach( it, jsonGet( r, "trace" ) ) {

    cJSON * one = cJSON_Duplicate( it, true );
    cJSON_DeleteItemFromObjectCaseSensitive( one, "ms" );
    cJSON_DeleteItemFromObjectCaseSensitive( one, "at" );
    cJSON_AddItemToArray( trace, one );
  }
  cJSON_AddItemToObject( out, "init", cJSON_Duplicate( jsonGet( r, "init" ), true ) );
  cJSON_Delete( r );
  return out;
}

static void parity( const char * t_dir, const char * t_id, const char * t_inputs ) {

  pkg_t p = { 0 };
  pkgOpen( &p, t_dir, t_id );
  vectorsOn( &p, DRV_CODE_WASM );
  vectorsOn( &p, DRV_CODE_NATIVE );
  cJSON * w = trialOn( &p, DRV_CODE_WASM, t_inputs );
  cJSON * n = trialOn( &p, DRV_CODE_NATIVE, t_inputs );
  char *  ws = cJSON_PrintUnformatted( w );
  char *  ns = cJSON_PrintUnformatted( n );
  TEST_ASSERT_EQUAL_STRING_MESSAGE( ws, ns, t_id );
  cJSON_free( ws );
  cJSON_free( ns );
  cJSON_Delete( w );
  cJSON_Delete( n );
  pkgClose( &p );
}

static void test_parity_t_sum( void ) {

  if ( testCodeReady( "sim/tests/packages/t_sum/t_sum.wasm" ) ) {

    parity( "sim/tests/packages/t_sum", "t_sum", "{\"a\":1.5,\"b\":-4}" );
  }
}

static void test_parity_demo_counter( void ) {

  if ( testCodeReady( "sdk/examples/demo_counter/driver.json sdk/examples/demo_counter/demo_counter.wasm" ) ) {

    parity( "sdk/examples/demo_counter", "demo_counter", "{\"in\":2.5}" );
  }
}

static void test_parity_demo_servo( void ) {

  if ( testCodeReady( "sdk/examples/demo_servo/driver.json sdk/examples/demo_servo/demo_servo.wasm" ) ) {

    memset( &s_dev, 0, sizeof s_dev );
    s_dev.regs[0x02] = 0xE2;
    s_dev.regs[0x05] = 0xE0;
    TEST_ASSERT_TRUE( fakeI2cAdd( -1, 0x40, fakeRegsXfer, &s_dev ) );
    parity( "sdk/examples/demo_servo", "demo_servo", "{\"angle\":45}" );
  }
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_parity_t_sum );
  RUN_TEST( test_parity_demo_counter );
  RUN_TEST( test_parity_demo_servo );
  return UNITY_END();
}
