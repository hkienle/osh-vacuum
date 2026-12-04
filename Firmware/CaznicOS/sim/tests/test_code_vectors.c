// test_code_vectors.c – Test vectors of code packages (M23 contract §2.7) on the native back end, and on wasm when
// the VM is built in: t_sum and the inline packages of code_env (logic steps, I2C, SPI and UART transcripts, the safe
// phase), the failure messages, what a run reports (exports, functions run, use), and drv.test of code packages
// (§2.8: phases, trace, log and its limits).
#include <stdio.h>
#include <string.h>

#include "base/json.h"
#include "base/mem.h"
#include "code_env.h"
#include "driver/drv_codevec.h"
#include "driver/drv_load.h"
#include "driver/drv_test.h"
#include "driver/drv_work.h"
#include "fake_i2c.h"
#include "hal_host.h"
#include "services/i2cbus.h"
#include "services/kvstore.h"
#include "test_env.h"
#include "unity.h"
#include "vm/drvvm.h"

static int32_t     s_live;
static fake_regs_t s_dev;

void setUp( void ) {

  testEnvBase();
  s_live = memLiveBlocks();
  codeEnvSetUp();
  drvWorkInit( false, false );
  kvstoreInit();
  halHostBoard()->rails[RAIL_3V3_EXT] = true;
  fakeI2cReset();
  i2cbusInit();
  memset( &s_dev, 0, sizeof s_dev );
  fakeI2cAdd( -1, 0x40, fakeRegsXfer, &s_dev );
}

void tearDown( void ) {

  halHostSetI2c( NULL );
  codeModReset();
  vmShutdown();  // the first module load starts the VM; its runtime stays until vmShutdown, as on the device
  kvstoreInit();
  codeEnvTearDown();
  TEST_ASSERT_EQUAL_INT32_MESSAGE( s_live, memLiveBlocks(), "memory blocks leaked" );
  TEST_ASSERT_EQUAL_UINT32_MESSAGE( 0, vmHeapUsed(), "VM memory left after vmShutdown" );
}

// Runs every vector of t_m; returns the number that failed and leaves the results in s_res.
static drv_vector_result_t s_res[8];
static int                 s_count;
static drv_codevec_t       s_o;

static int run( const drv_model_t * t_m, uint8_t t_backend, const uint8_t * t_wasm, size_t t_len ) {

  s_o = ( drv_codevec_t ){ .backend = t_backend, .wasm = t_wasm, .wasmLen = t_len };
  return drvCodeVecRun( t_m, &s_o, s_res, 8, &s_count );
}

static void expectPass( const char * t_id ) {

  drv_model_t * m      = codeEnvLoad( t_id, NULL );
  int           failed = run( m, DRV_CODE_NONE, NULL, 0 );
  TEST_ASSERT_EQUAL_INT_MESSAGE( 0, failed, failed ? s_res[0].msg : t_id );
  TEST_ASSERT_TRUE( s_count >= 1 );
  TEST_ASSERT_TRUE( s_o.loaded );
  drvModelFree( m );
}

// A variant of a package's manifest (t_from replaced by t_to, single quotes allowed) fails its first vector with a
// message that contains t_part.
static void expectFail( const char * t_id, const char * t_from, const char * t_to, const char * t_part, int t_line ) {

  static char text[4096];
  const char * base = codeEnvManifest( t_id );
  char         from[256], to[256];
  snprintf( from, sizeof from, "%s", t_from );
  snprintf( to, sizeof to, "%s", t_to );
  for ( char * c = from; *c; ++c ) *c = '\'' == *c ? '"' : *c;
  for ( char * c = to; *c; ++c ) *c = '\'' == *c ? '"' : *c;
  const char * at = strstr( base, from );
  TEST_ASSERT_NOT_NULL_MESSAGE( at, t_from );
  snprintf( text, sizeof text, "%.*s%s%s", (int)( at - base ), base, to, at + strlen( from ) );
  drv_model_t * m = codeEnvLoad( t_id, text );
  drv_vector_result_t r;
  int                 k = drvCodeVecFirstFailure( m, NULL, &r );
  char                msg[200];
  snprintf( msg, sizeof msg, "line %d: wanted \"%s\", got \"%s\"", t_line, t_part, k >= 0 ? r.msg : "a pass" );
  TEST_ASSERT_TRUE_MESSAGE( k >= 0 && !r.pass && strstr( r.msg, t_part ), msg );
  drvModelFree( m );
}

#define FAILS( t_id, t_from, t_to, t_part ) expectFail( ( t_id ), ( t_from ), ( t_to ), ( t_part ), __LINE__ )

// ---------------------------------------------------------------- passing vectors

static void test_t_sum_native( void ) {

  drv_model_t * m = codeEnvLoad( "t_sum", NULL );
  TEST_ASSERT_EQUAL_UINT8( DRV_CODE_NATIVE, drvCodeVecBackend( m, DRV_CODE_NONE ) );
  TEST_ASSERT_EQUAL_INT( 0, run( m, DRV_CODE_NATIVE, NULL, 0 ) );
  TEST_ASSERT_EQUAL_INT( 1, s_count );
  TEST_ASSERT_EQUAL_STRING( "adds and counts", s_res[0].name );
  TEST_ASSERT_TRUE( s_res[0].pass );
  TEST_ASSERT_TRUE( s_o.ran[VM_FN_INIT] );
  TEST_ASSERT_TRUE( s_o.ran[VM_FN_POLL] );
  TEST_ASSERT_FALSE( s_o.ran[VM_FN_WRITE] );
  TEST_ASSERT_EQUAL_HEX8( ( 1u << VM_FN_INIT ) | ( 1u << VM_FN_POLL ), s_o.exports );
  TEST_ASSERT_EQUAL_UINT32( 0, s_o.use[VM_FN_POLL].insns );  // native code is not metered
  drvModelFree( m );
}

static void test_t_sum_wasm( void ) {

  if ( !testCodeReady( "sim/tests/packages/t_sum/t_sum.wasm" ) ) {

    return;
  }
  size_t        len;
  char *        wasm = testReadFile( "sim/tests/packages/t_sum/t_sum.wasm", &len );
  drv_model_t * m    = codeEnvLoad( "t_sum", NULL );
  int           failed = run( m, DRV_CODE_WASM, (const uint8_t *)wasm, len );
  TEST_ASSERT_EQUAL_INT_MESSAGE( 0, failed, s_res[0].msg );
  TEST_ASSERT_TRUE( s_o.use[VM_FN_POLL].insns > 0 );  // the VM counts instructions
  TEST_ASSERT_EQUAL_HEX8( ( 1u << VM_FN_INIT ) | ( 1u << VM_FN_POLL ), s_o.exports );
  // the VM's runtime stays up after the first run; a second run must leave nothing behind
  int32_t live = memLiveBlocks();
  size_t  heap = vmHeapUsed();
  TEST_ASSERT_EQUAL_INT( 0, run( m, DRV_CODE_WASM, (const uint8_t *)wasm, len ) );
  TEST_ASSERT_EQUAL_INT32_MESSAGE( live, memLiveBlocks(), "a second run leaked" );
  TEST_ASSERT_EQUAL_UINT32( heap, vmHeapUsed() );
  drvModelFree( m );
  memFree( wasm );
}

static void test_logic_steps( void ) {

  expectPass( "t_trap" );
  expectPass( "t_store" );  // a fresh scratch store: "last" is invalid
}

static void test_i2c_transcript_with_safe_phase( void ) {

  expectPass( "t_flap" );
  TEST_ASSERT_TRUE( s_o.ran[VM_FN_WRITE] );
  TEST_ASSERT_TRUE( s_o.ran[VM_FN_SAFE] );
  TEST_ASSERT_EQUAL_HEX8( 0x3E, s_o.exports );  // init, poll, write, stop, safe; no detect
}

static void test_spi_transcript( void ) { expectPass( "t_spix" ); }

static void test_uart_transcript( void ) {

  expectPass( "t_uartx" );
  TEST_ASSERT_EQUAL_INT( 2, s_count );  // the answer and the timeout
}

static void test_open_learns_exports( void ) {

  drv_model_t * m = codeEnvLoad( "t_flap", NULL );
  drv_codevec_t o = { 0 };
  TEST_ASSERT_TRUE( drvCodeVecOpen( m, &o ) );
  TEST_ASSERT_EQUAL_HEX8( 0x3E, o.exports );
  drvModelFree( m );
}

// ---------------------------------------------------------------- failing vectors

static void test_failure_messages( void ) {

  FAILS( "t_flap", "'poll':['w 07','r 2A']", "'poll':['w 08','r 2A']", "poll" );
  FAILS( "t_flap", "'write':['w 06 05']", "'write':['w 06 06']", "write" );
  FAILS( "t_flap", "'init':['w 00 20']", "'init':['w 00 20','w 01 00']", "init" );
  FAILS( "t_flap", "'expect':{'at':42,'armed':true}", "'expect':{'at':43,'armed':true}", "at" );
  FAILS( "t_flap", "'safe':['w FD 10','w FE 01']", "'safe':['w FD 10']", "safe" );  // drv_safe sent more
  FAILS( "t_flap", "'safe':['w FD 10','w FE 01']", "'safe':['w FD 11','w FE 01']", "safe" );
  FAILS( "t_trap", "'expect':{'n':2}}", "'expect':{'n':3}}", "step 1" );
  FAILS( "t_trap", "{'after_ms':40", "{'inputs':{'mode':1},'after_ms':40", "step 1: drv_poll" );  // a trap
  FAILS( "t_trap", "{'after_ms':40", "{'inputs':{'mode':2},'after_ms':40", "step 1: drv_poll" );  // its budget
  FAILS( "t_trap", "{'after_ms':40", "{'inputs':{'mode':3},'after_ms':40", "step 1: drv_poll" );  // a negative return
  FAILS( "t_trap", "{'after_ms':40", "{'after_ms':30", "after_ms" );                              // not a multiple
  FAILS( "t_trap", "{'after_ms':40", "{'after_ms':1000000000", "at most 1000 times" );             // a check stays short
  FAILS( "t_spix", "'poll':['x 01 00','r 00 2A']", "'poll':['w 01 00']", "poll" );
  FAILS( "t_uartx", "'poll':['tx 3F','rx 4F 4B']", "'poll':['tx 3F','rx 4F 4B 4F 4B 4F 4B 4F 4B 4F']", "poll" );
  FAILS( "t_uartx", "'init':['tx 41 54 0D']", "'init':['tx 41 54']", "init" );
}

// ---------------------------------------------------------------- drv.test (§2.8)

static cJSON * testRun( const char * t_id, const char * t_inputs, int t_polls ) {

  drv_model_t *   m      = codeEnvLoad( t_id, NULL );
  char            json[64];
  snprintf( json, sizeof json, "%s", t_inputs ? t_inputs : "{}" );
  for ( char * c = json; *c; ++c ) *c = '\'' == *c ? '"' : *c;
  cJSON *         inputs = cJSON_Parse( json );
  drv_test_args_t a      = { .addr = 0x40, .muxCh = -1, .inputs = inputs, .polls = t_polls, .trace = true,
                             .backend = DRV_CODE_NATIVE };
  cJSON *         r      = cJSON_CreateObject();
  char            msg[96] = "";
  TEST_ASSERT_EQUAL_MESSAGE( ERR_OK, drvTestRun( m, &a, r, msg, sizeof msg ), msg );
  cJSON_Delete( inputs );
  drvModelFree( m );
  return r;
}

static void test_drv_test_actuator_phases_and_safe( void ) {

  s_dev.regs[0x07] = 0x2A;
  cJSON * r = testRun( "t_flap", "{'pos':9}", 2 );
  TEST_ASSERT_TRUE( cJSON_IsNull( jsonGet( r, "detect" ) ) );
  TEST_ASSERT_TRUE( cJSON_IsTrue( jsonGet( jsonGet( r, "init" ), "ok" ) ) );
  TEST_ASSERT_EQUAL_INT( 2, cJSON_GetArraySize( jsonGet( r, "polls" ) ) );
  const cJSON * out = jsonGet( cJSON_GetArrayItem( jsonGet( r, "polls" ), 1 ), "outputs" );
  TEST_ASSERT_EQUAL_INT( 42, (int)jsonNum( out, "at", 0 ) );
  TEST_ASSERT_EQUAL_HEX8( 9, s_dev.regs[0x06] );
  TEST_ASSERT_EQUAL_HEX8( 0x01, s_dev.regs[0xFE] );  // drv_safe after the host's bytes
  TEST_ASSERT_EQUAL_HEX8( 0x10, s_dev.regs[0xFD] );
  char * trace = cJSON_PrintUnformatted( jsonGet( r, "trace" ) );
  const char * safe = strstr( trace, "\"phase\":\"safe\"" );
  TEST_ASSERT_NOT_NULL_MESSAGE( safe, trace );
  TEST_ASSERT_NOT_NULL_MESSAGE( strstr( safe, "FD 10" ), trace );
  TEST_ASSERT_NOT_NULL_MESSAGE( strstr( strstr( safe, "FD 10" ), "FE 01" ), trace );  // host bytes first
  cJSON_free( trace );
  const cJSON * code = jsonGet( r, "code" );
  TEST_ASSERT_EQUAL_STRING( "native", jsonStr( code, "backend", "" ) );
  TEST_ASSERT_NOT_NULL( jsonGet( jsonGet( code, "use" ), "drv_poll" ) );
  TEST_ASSERT_EQUAL_INT( 0, cJSON_GetArraySize( jsonGet( code, "log" ) ) );
  TEST_ASSERT_EQUAL_INT( 0, (int)jsonNum( code, "log_dropped", -1 ) );
  TEST_ASSERT_EQUAL_INT( 1, g_codeEnv.calls[VM_FN_STOP] );  // drv_stop at the end
  cJSON_Delete( r );
}

// Code logic: no bus, an empty trace, polls spaced by period_ms; the log keeps 16 lines and counts the rest.
static void test_drv_test_logic_log( void ) {

  uint64_t t0 = halNowUs();
  cJSON *  r  = testRun( "t_trap", "{'mode':5}", 20 );
  TEST_ASSERT_UINT64_WITHIN( 40000, 19 * 20000, halNowUs() - t0 );
  TEST_ASSERT_EQUAL_INT( 0, cJSON_GetArraySize( jsonGet( r, "trace" ) ) );
  TEST_ASSERT_EQUAL_INT( 20, (int)jsonNum( jsonGet( cJSON_GetArrayItem( jsonGet( r, "polls" ), 19 ), "outputs" ), "n", 0 ) );
  const cJSON * code = jsonGet( r, "code" );
  const cJSON * log  = jsonGet( code, "log" );
  int           kept = cJSON_GetArraySize( log );
  TEST_ASSERT_TRUE( kept >= 5 && kept <= 16 );
  TEST_ASSERT_EQUAL_STRING( "started", cJSON_GetArrayItem( log, 0 )->valuestring );
  TEST_ASSERT_EQUAL_STRING( "poll", cJSON_GetArrayItem( log, 1 )->valuestring );
  TEST_ASSERT_EQUAL_INT( 21, kept + (int)jsonNum( code, "log_dropped", 0 ) );  // 5 at once, then 5 per second
  cJSON_Delete( r );
}

static void test_drv_test_trap_ends_the_run( void ) {

  cJSON *       r     = testRun( "t_trap", "{'mode':1}", 5 );
  const cJSON * polls = jsonGet( r, "polls" );
  TEST_ASSERT_EQUAL_INT( 1, cJSON_GetArraySize( polls ) );  // a dead instance runs nothing more
  const cJSON * err = jsonGet( cJSON_GetArrayItem( polls, 0 ), "err" );
  TEST_ASSERT_EQUAL_STRING( "trap", jsonStr( err, "code", "" ) );
  cJSON_Delete( r );
  r   = testRun( "t_trap", "{'mode':2}", 2 );
  err = jsonGet( cJSON_GetArrayItem( jsonGet( r, "polls" ), 0 ), "err" );
  TEST_ASSERT_EQUAL_STRING( "budget", jsonStr( err, "code", "" ) );
  cJSON_Delete( r );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_t_sum_native );
  RUN_TEST( test_t_sum_wasm );
  RUN_TEST( test_logic_steps );
  RUN_TEST( test_i2c_transcript_with_safe_phase );
  RUN_TEST( test_spi_transcript );
  RUN_TEST( test_uart_transcript );
  RUN_TEST( test_open_learns_exports );
  RUN_TEST( test_failure_messages );
  RUN_TEST( test_drv_test_actuator_phases_and_safe );
  RUN_TEST( test_drv_test_logic_log );
  RUN_TEST( test_drv_test_trap_ends_the_run );
  return UNITY_END();
}
