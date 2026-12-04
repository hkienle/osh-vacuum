// test_drv_exec.c – Op interpreter (PLAN §5.3.1, §5.4 "Execute"): every op, byte templates, decoding, virtual time,
// until/repeat/call frames, vars and locals, error codes with op paths, the runtime op guard, framebuffer ops, the
// trace hook and the real bus path through i2cbus (multiplexer channel, waits on the HAL clock).
#include <math.h>
#include <string.h>

#include "base/hexbytes.h"
#include "base/mem.h"
#include "driver/drv_exec.h"
#include "driver/drv_load.h"
#include "fake_i2c.h"
#include "graph_env.h"
#include "hal_host.h"
#include "services/i2cbus.h"
#include "test_env.h"
#include "unity.h"

#define H "'driver':1,'id':'tt','version':'1.0.0','name':'T','summary':'S','category':'sensor','i2c':{'addr':['0x44'],'aux':['0x0C']}"

enum { kMaxRec = 160 };

typedef struct {
  uint8_t addr;
  bool    aux;
  uint8_t w[kI2cXferMax];
  size_t  wn;
  size_t  rn;
} rec_t;

static rec_t   s_rec[kMaxRec];
static int     s_recN;
static uint8_t s_answer[16][kI2cXferMax];  // queued read answers
static int     s_answerN, s_answerAt;
static int     s_nackAt;                   // transaction index to NACK, -1 = none
static int     s_traces;
static bool    s_traceHadRead;

typedef struct {
  drv_model_t * m;
  drv_inst_t    inst;
  double        nums[80];
  uint8_t       bufs[kDrvMaxBufBytes];
  uint16_t      lens[kDrvMaxBufs];
  uint8_t       fb[2048];
  drv_bus_t     bus;
  node_err_t    err;
} bench_t;

static bench_t B;

static err_t busFn( drv_bus_t * t_bus, uint8_t t_addr, bool t_aux, const uint8_t * t_w, size_t t_wn, uint8_t * t_r, size_t t_rn ) {

  (void)t_bus;
  int idx = s_recN;
  if ( s_recN < kMaxRec ) {

    rec_t * r = &s_rec[s_recN++];
    r->addr = t_addr, r->aux = t_aux, r->wn = t_wn, r->rn = t_rn;
    memcpy( r->w, t_w, t_wn );
  }
  if ( idx == s_nackAt ) {

    return ERR_NACK;
  }
  if ( t_rn ) {

    memcpy( t_r, s_answerAt < s_answerN ? s_answer[s_answerAt] : (uint8_t[kI2cXferMax]){ 0 }, t_rn );
    s_answerAt++;
  }
  return ERR_OK;
}

static void traceFn( drv_bus_t * t_bus, uint8_t t_addr, bool t_aux, const uint8_t * t_w, size_t t_wn, const uint8_t * t_r,
                     size_t t_rn, uint32_t t_us, err_t t_err ) {

  (void)t_bus, (void)t_addr, (void)t_aux, (void)t_w, (void)t_wn, (void)t_us, (void)t_err;
  s_traces++;
  s_traceHadRead = t_rn && t_r;
}

static void answer( const char * t_hex ) {

  size_t n = 0;
  TEST_ASSERT_TRUE( hexParse( t_hex, s_answer[s_answerN++], NULL, kI2cXferMax, &n ) );
}

void setUp( void ) {

  testEnvBase();
  memset( &B, 0, sizeof B );
  s_recN = s_answerN = s_answerAt = s_traces = 0;
  s_nackAt = -1;
}

void tearDown( void ) { drvModelFree( B.m ); }

static void openDrv( const char * t_json ) {

  char *     text = graphEnvJson( t_json );
  problem_t  items[4];
  problems_t p;
  problemsInit( &p, items, 4 );
  err_t err = drvLoad( text, strlen( text ), false, &B.m, &p );
  memFree( text );
  TEST_ASSERT_EQUAL_MESSAGE( ERR_OK, err, p.count ? items[0].msg : "?" );
  B.inst = ( drv_inst_t ){ .m = B.m, .nums = B.nums, .bufs = B.bufs, .bufLens = B.lens, .fb = B.m->isDisplay ? B.fb : NULL, .addr = 0x44 };
  B.bus  = ( drv_bus_t ){ .xfer = busFn, .virtualTime = true };
  drvInstReset( &B.inst );
}

static err_t run( uint16_t t_seq ) { return drvExecRun( &B.inst, t_seq, &B.bus, &B.err ); }

static double out( uint8_t t_k ) { return B.nums[B.m->outBase + t_k]; }

static void expectWrite( int t_k, const char * t_hex ) {

  uint8_t want[kI2cXferMax];
  size_t  n = 0;
  TEST_ASSERT_TRUE( hexParse( t_hex, want, NULL, kI2cXferMax, &n ) );
  TEST_ASSERT_TRUE_MESSAGE( t_k < s_recN, "transaction missing" );
  TEST_ASSERT_EQUAL_size_t( n, s_rec[t_k].wn );
  TEST_ASSERT_EQUAL_HEX8_ARRAY( want, s_rec[t_k].w, n );
}

static void test_templates_and_encodings( void ) {

  openDrv( "{" H ",'params':[{'id':'x','name':'X','type':'num','default':4660},{'id':'y','name':'Y','type':'num','default':0}],"
        "'init':[{'w':'01 {x:u16be} {x:u16le} {y:u32be} {y:u32le} {300} {-1} {nan} {x / 0}'}]}" );
  B.nums[0] = 0x1234;
  B.nums[1] = 0x01020304;
  TEST_ASSERT_EQUAL( ERR_OK, run( DRV_SEQ_INIT ) );
  TEST_ASSERT_EQUAL_INT( 1, s_recN );
  expectWrite( 0, "01 12 34 34 12 01 02 03 04 04 03 02 01 2C FF 00 00" );
  TEST_ASSERT_EQUAL_HEX8( 0x44, s_rec[0].addr );
  TEST_ASSERT_FALSE( s_rec[0].aux );
}

static void test_read_decode_and_outputs( void ) {

  openDrv( "{" H ",'outputs':[{'id':'a','name':'A','type':'num'},{'id':'b','name':'B','type':'num'},{'id':'c','name':'C','type':'num'},"
        "{'id':'n','name':'N','type':'num'},{'id':'f','name':'F','type':'num'},{'id':'z','name':'Z','type':'num'}],"
        "'init':[],'poll':{'every_ms':10,'ops':[{'w':'05','r':6,'to':'d'},"
        "{'set':{'a':'u16be(d,0)','b':'s16le(d,2)','c':'u24be(d,3)','n':'len(d)','f':'crc8(d,0,2,0x31,0xFF)','z':'nan'}}]}}" );
  answer( "BE EF 00 80 12 34" );
  TEST_ASSERT_EQUAL( ERR_OK, run( DRV_SEQ_POLL ) );
  expectWrite( 0, "05" );
  TEST_ASSERT_EQUAL_size_t( 6, s_rec[0].rn );
  TEST_ASSERT_EQUAL_DOUBLE( 0xBEEF, out( 0 ) );
  TEST_ASSERT_EQUAL_DOUBLE( -32768, out( 1 ) );
  TEST_ASSERT_EQUAL_DOUBLE( 0x801234, out( 2 ) );
  TEST_ASSERT_EQUAL_DOUBLE( 6, out( 3 ) );
  TEST_ASSERT_EQUAL_DOUBLE( 0x92, out( 4 ) );  // Sensirion's documented CRC of BE EF
  TEST_ASSERT_TRUE( isnan( out( 5 ) ) );
  TEST_ASSERT_EQUAL_UINT16( 6, B.lens[0] );
}

static void test_wait_on_virtual_time( void ) {

  openDrv( "{" H ",'init':[{'wait':2.5},{'wait':0.25}]}" );
  TEST_ASSERT_EQUAL( ERR_OK, run( DRV_SEQ_INIT ) );
  TEST_ASSERT_EQUAL_UINT64( 2750, B.bus.nowUs );
}

static void test_check_failure_reports_op_and_message( void ) {

  openDrv( "{" H ",'init':[{'w':'00','r':1,'to':'id'},{'check':'u8(id,0) == 0xB4','else':'wrong chip id'}]}" );
  answer( "B3" );
  TEST_ASSERT_EQUAL( ERR_CHECK, run( DRV_SEQ_INIT ) );
  TEST_ASSERT_EQUAL_STRING( "init", B.err.seq );
  TEST_ASSERT_EQUAL_STRING( "init/1", B.err.op );
  TEST_ASSERT_EQUAL_STRING( "check", B.err.code );
  TEST_ASSERT_EQUAL_STRING( "wrong chip id", B.err.msg );
  // without else
  drvModelFree( B.m );
  openDrv( "{" H ",'init':[{'check':'0'}]}" );
  TEST_ASSERT_EQUAL( ERR_CHECK, run( DRV_SEQ_INIT ) );
  TEST_ASSERT_EQUAL_STRING( "check failed", B.err.msg );
}

static void test_if_then_else( void ) {

  openDrv( "{" H ",'params':[{'id':'p','name':'P','type':'num','default':0}],"
        "'init':[{'if':'p > 1','then':[{'w':'01'}],'else':[{'w':'02'},{'w':'03'}]},{'if':'p','then':[{'w':'04'}]},{'w':'05'}]}" );
  B.nums[0] = 0;
  TEST_ASSERT_EQUAL( ERR_OK, run( DRV_SEQ_INIT ) );
  TEST_ASSERT_EQUAL_INT( 3, s_recN );
  expectWrite( 0, "02" ), expectWrite( 1, "03" ), expectWrite( 2, "05" );
  s_recN    = 0;
  B.nums[0] = 2;
  TEST_ASSERT_EQUAL( ERR_OK, run( DRV_SEQ_INIT ) );
  TEST_ASSERT_EQUAL_INT( 3, s_recN );
  expectWrite( 0, "01" ), expectWrite( 1, "04" ), expectWrite( 2, "05" );
}

static void test_until_success_and_timeout( void ) {

  openDrv( "{" H ",'outputs':[{'id':'o','name':'O','type':'num'}],'init':[],"
        "'poll':{'every_ms':100,'ops':[{'until':'u8(s,0) & 4','do':[{'w':'4F','r':1,'to':'s'}],'timeout':5,'every':1},{'set':{'o':'u8(s,0)'}}]}}" );
  answer( "00" ), answer( "00" ), answer( "04" );
  TEST_ASSERT_EQUAL( ERR_OK, run( DRV_SEQ_POLL ) );
  TEST_ASSERT_EQUAL_INT( 3, s_recN );
  TEST_ASSERT_EQUAL_UINT64( 2000, B.bus.nowUs );  // two waits of `every`
  TEST_ASSERT_EQUAL_DOUBLE( 4, out( 0 ) );
  // never ready: body at 0, 1, …, 5 ms, then the timeout
  s_recN = s_answerN = s_answerAt = 0;
  B.bus.nowUs = 0;
  TEST_ASSERT_EQUAL( ERR_TIMEOUT, run( DRV_SEQ_POLL ) );
  TEST_ASSERT_EQUAL_INT( 6, s_recN );
  TEST_ASSERT_EQUAL_STRING( "timeout", B.err.code );
  TEST_ASSERT_EQUAL_STRING( "poll/0", B.err.op );
  TEST_ASSERT_EQUAL_STRING( "condition not met within 5 ms", B.err.msg );
}

static void test_repeat_counter_and_call( void ) {

  openDrv( "{" H ",'seq':{'px':[{'w':'{base + k}'}]},'init':[{'set':{'base':'0x10'}},{'repeat':3,'as':'k','do':[{'call':'px'},{'w':'{k}'}]},{'repeat':2,'do':[{'w':'AA'}]}]}" );
  TEST_ASSERT_EQUAL( ERR_OK, run( DRV_SEQ_INIT ) );
  TEST_ASSERT_EQUAL_INT( 8, s_recN );
  expectWrite( 0, "10" ), expectWrite( 1, "00" ), expectWrite( 2, "11" ), expectWrite( 3, "01" );
  expectWrite( 4, "12" ), expectWrite( 5, "02" ), expectWrite( 6, "AA" ), expectWrite( 7, "AA" );
  // a named sequence runs on its own too
  s_recN = 0;
  TEST_ASSERT_EQUAL( ERR_OK, run( DRV_SEQ_NAMED ) );
  TEST_ASSERT_EQUAL_INT( 1, s_recN );
  expectWrite( 0, "00" );  // locals start as NaN on every run → byte 0
}

static void test_vars_persist_locals_reset( void ) {

  openDrv( "{" H ",'outputs':[{'id':'o','name':'O','type':'num'},{'id':'q','name':'Q','type':'num'}],'vars':{'acc':10},'init':[],"
        "'poll':{'every_ms':10,'ops':[{'set':{'q':'isnan(x) ? 1 : 2'}},{'set':{'x':'5','acc':'acc + 1'}},{'set':{'o':'acc'}}]}}" );
  TEST_ASSERT_EQUAL( ERR_OK, run( DRV_SEQ_POLL ) );
  TEST_ASSERT_EQUAL( ERR_OK, run( DRV_SEQ_POLL ) );
  TEST_ASSERT_EQUAL_DOUBLE( 12, out( 0 ) );
  TEST_ASSERT_EQUAL_DOUBLE( 1, out( 1 ) );
  drvInstReset( &B.inst );
  TEST_ASSERT_TRUE( isnan( out( 0 ) ) );
  TEST_ASSERT_EQUAL_DOUBLE( 10, B.nums[B.m->varBase] );
}

static void test_bus_errors_and_aux( void ) {

  openDrv( "{" H ",'init':[{'w':'10','at':'0x0C'},{'w':'01'},{'writes':['02','03']}]}" );
  TEST_ASSERT_EQUAL( ERR_OK, run( DRV_SEQ_INIT ) );
  TEST_ASSERT_EQUAL_INT( 4, s_recN );
  TEST_ASSERT_EQUAL_HEX8( 0x0C, s_rec[0].addr );
  TEST_ASSERT_TRUE( s_rec[0].aux );
  TEST_ASSERT_EQUAL_HEX8( 0x44, s_rec[1].addr );
  s_recN   = 0;
  s_nackAt = 2;  // inside `writes`
  TEST_ASSERT_EQUAL( ERR_NACK, run( DRV_SEQ_INIT ) );
  TEST_ASSERT_EQUAL_INT( 3, s_recN );
  TEST_ASSERT_EQUAL_STRING( "nack", B.err.code );
  TEST_ASSERT_EQUAL_STRING( "init/2", B.err.op );
  TEST_ASSERT_EQUAL_STRING( "no answer from 0x44", B.err.msg );
  s_recN   = 0;
  s_nackAt = 0;
  TEST_ASSERT_EQUAL( ERR_NACK, run( DRV_SEQ_INIT ) );
  TEST_ASSERT_EQUAL_STRING( "no answer from 0x0C", B.err.msg );
}

static void test_read_outside_buffer_is_range( void ) {

  openDrv( "{" H ",'outputs':[{'id':'o','name':'O','type':'num'}],'init':[],"
        "'poll':{'every_ms':10,'ops':[{'w':'00','r':2,'to':'d'},{'if':'1','then':[{'set':{'o':'u16be(d,1)'}}]}]}}" );
  TEST_ASSERT_EQUAL( ERR_RANGE, run( DRV_SEQ_POLL ) );
  TEST_ASSERT_EQUAL_STRING( "range", B.err.code );
  TEST_ASSERT_EQUAL_STRING( "poll/1/then/0", B.err.op );
  // a buffer never read in this run has length 0
  drvModelFree( B.m );
  openDrv( "{" H ",'outputs':[{'id':'o','name':'O','type':'num'}],'init':[],"
        "'poll':{'every_ms':10,'ops':[{'if':'0','then':[{'w':'00','r':2,'to':'d'}]},{'set':{'o':'u8(d,0)'}}]}}" );
  TEST_ASSERT_EQUAL( ERR_RANGE, run( DRV_SEQ_POLL ) );
}

static void test_runtime_op_guard( void ) {

  openDrv( "{" H ",'init':[{'repeat':64,'do':[{'repeat':64,'do':[{'set':{'x':'1'}}]}]}]}" );
  TEST_ASSERT_EQUAL( ERR_BUDGET, run( DRV_SEQ_INIT ) );
  TEST_ASSERT_EQUAL_STRING( "budget", B.err.code );
  TEST_ASSERT_EQUAL_STRING( "more than 2000 ops in one run", B.err.msg );
}

static void test_framebuffer_ops( void ) {

  openDrv( "{" H ",'display':{'width':16,'height':16,'flush':[{'w':'00 21'},{'fb':{'prefix':'40','chunk':10}},"
        "{'fb_pages':{'cmd':'00 {0xB0 + page}','prefix':'40','chunk':10}}]},'init':[]}" );
  for ( int k = 0; k < 32; ++k ) {

    B.fb[k] = (uint8_t)k;
  }
  TEST_ASSERT_EQUAL( ERR_OK, run( DRV_SEQ_FLUSH ) );
  TEST_ASSERT_EQUAL_INT( 1 + 4 + 2 * 3, s_recN );
  expectWrite( 0, "00 21" );
  expectWrite( 1, "40 00 01 02 03 04 05 06 07 08 09" );
  expectWrite( 4, "40 1E 1F" );
  expectWrite( 5, "00 B0" );
  expectWrite( 6, "40 00 01 02 03 04 05 06 07 08 09" );
  expectWrite( 7, "40 0A 0B 0C 0D 0E 0F" );
  expectWrite( 8, "00 B1" );
  expectWrite( 10, "40 1A 1B 1C 1D 1E 1F" );
  // without a framebuffer (misuse) the op fails instead of reading through NULL
  B.inst.fb = NULL;
  TEST_ASSERT_EQUAL( ERR_RANGE, run( DRV_SEQ_FLUSH ) );
}

// Template values beyond the integer range go out as the low 32 bits of their integer part (no undefined cast).
static void test_huge_template_values( void ) {

  static const double kIn[]   = { 4294967297.0, -2.0, 1e300, -1e300, 1.5e10, -1.5e10 };
  static const char * kWant[] = { "00 00 00 01", "FF FF FF FE", "00 00 00 00", "00 00 00 00", "7E 11 D6 00", "81 EE 2A 00" };
  openDrv( "{" H ",'params':[{'id':'y','name':'Y','type':'num','default':0}],'init':[{'w':'{y:u32be}'}]}" );
  for ( int k = 0; k < 6; ++k ) {

    B.nums[0] = kIn[k];
    TEST_ASSERT_EQUAL( ERR_OK, run( DRV_SEQ_INIT ) );
    expectWrite( k, kWant[k] );
  }
}

// A model whose op names an expression or template that does not exist (a loader bug) fails the op instead of
// reading past the tables.
static void test_missing_expression_or_template_fails_the_op( void ) {

  openDrv( "{" H ",'init':[{'check':'1 > 0'},{'w':'01 {1 + 1}'}]}" );
  drv_op_t * ops = &B.m->ops[B.m->seqs[DRV_SEQ_INIT].first];
  ops[0].expr    = kDrvNone;
  TEST_ASSERT_EQUAL( ERR_RANGE, run( DRV_SEQ_INIT ) );
  TEST_ASSERT_NOT_NULL( strstr( B.err.msg, "no expression" ) );
  ops[0].expr = 0;
  ops[1].tpl  = B.m->tplCount;
  TEST_ASSERT_EQUAL( ERR_RANGE, run( DRV_SEQ_INIT ) );
  TEST_ASSERT_NOT_NULL( strstr( B.err.msg, "no template" ) );
  TEST_ASSERT_EQUAL_INT( 0, s_recN );
}

// A prefix that cannot be built (here it reads a buffer that holds nothing yet) stops the op: no pixel data goes out
// without its prefix, where the display would take it for commands.
static void test_framebuffer_prefix_failure_sends_nothing( void ) {

  openDrv( "{" H ",'display':{'width':16,'height':16,'flush':[{'fb':{'prefix':'{u8(d, 0)}','chunk':10}}]},"
           "'init':[{'r':1,'to':'d'}]}" );
  TEST_ASSERT_EQUAL( ERR_RANGE, run( DRV_SEQ_FLUSH ) );
  TEST_ASSERT_EQUAL_INT( 0, s_recN );
  TEST_ASSERT_EQUAL_STRING( "range", B.err.code );
}

static void test_missing_sequence_and_trace( void ) {

  openDrv( "{" H ",'init':[{'w':'01','r':1,'to':'d'},{'w':'02'}]}" );
  TEST_ASSERT_EQUAL( ERR_OK, run( DRV_SEQ_DEINIT ) );
  TEST_ASSERT_EQUAL( ERR_OK, run( 99 ) );
  TEST_ASSERT_EQUAL_INT( 0, s_recN );
  B.bus.trace = traceFn;
  TEST_ASSERT_EQUAL( ERR_OK, run( DRV_SEQ_INIT ) );
  TEST_ASSERT_EQUAL_INT( 2, s_traces );
  s_traces = 0;
  s_recN   = 0;
  s_nackAt = 0;
  TEST_ASSERT_EQUAL( ERR_NACK, run( DRV_SEQ_INIT ) );
  TEST_ASSERT_EQUAL_INT( 1, s_traces );  // the failed transaction is traced, without read data
  TEST_ASSERT_FALSE( s_traceHadRead );
}

static void test_real_bus_through_i2cbus( void ) {

  static fake_regs_t dev;
  memset( &dev, 0, sizeof dev );
  dev.regs[0x10] = 0x5A;
  halHostBoard()->rails[RAIL_3V3_EXT] = true;
  fakeI2cReset();
  fakeI2cSetMux( 0x70 );
  TEST_ASSERT_TRUE( fakeI2cAdd( 2, 0x44, fakeRegsXfer, &dev ) );
  i2cbusInit();
  i2cbusConfigure( 400000, 0x70 );
  openDrv( "{" H ",'outputs':[{'id':'o','name':'O','type':'num'}],'init':[{'w':'20 07'},{'wait':3}],"
        "'poll':{'every_ms':10,'ops':[{'w':'10','r':1,'to':'d'},{'set':{'o':'u8(d,0)'}}]}}" );
  drvBusI2c( &B.bus, 2 );
  uint64_t t0 = halNowUs();
  TEST_ASSERT_EQUAL( ERR_OK, run( DRV_SEQ_INIT ) );
  TEST_ASSERT_TRUE( halNowUs() - t0 >= 3000 );  // waits use the HAL clock
  TEST_ASSERT_EQUAL_HEX8( 0x07, dev.regs[0x20] );
  TEST_ASSERT_EQUAL( ERR_OK, run( DRV_SEQ_POLL ) );
  TEST_ASSERT_EQUAL_DOUBLE( 0x5A, out( 0 ) );
  // the channel is selected before every transaction: mux, init write, mux, poll write-read
  TEST_ASSERT_EQUAL_UINT32( 4, fakeI2cXfers() );
  TEST_ASSERT_EQUAL_HEX8( 0x70, fakeI2cLogAt( 0 )->addr );
  TEST_ASSERT_EQUAL_HEX8( 0x04, fakeI2cLogAt( 0 )->w[0] );
  TEST_ASSERT_EQUAL_HEX8( 0x70, fakeI2cLogAt( 2 )->addr );
  // a device that is not there
  drvBusI2c( &B.bus, 1 );
  TEST_ASSERT_EQUAL( ERR_NACK, run( DRV_SEQ_POLL ) );
  TEST_ASSERT_EQUAL_UINT32( 1, i2cbusErrors() );
  halHostSetI2c( NULL );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_templates_and_encodings );
  RUN_TEST( test_framebuffer_prefix_failure_sends_nothing );
  RUN_TEST( test_missing_expression_or_template_fails_the_op );
  RUN_TEST( test_huge_template_values );
  RUN_TEST( test_read_decode_and_outputs );
  RUN_TEST( test_wait_on_virtual_time );
  RUN_TEST( test_check_failure_reports_op_and_message );
  RUN_TEST( test_if_then_else );
  RUN_TEST( test_until_success_and_timeout );
  RUN_TEST( test_repeat_counter_and_call );
  RUN_TEST( test_vars_persist_locals_reset );
  RUN_TEST( test_bus_errors_and_aux );
  RUN_TEST( test_read_outside_buffer_is_range );
  RUN_TEST( test_runtime_op_guard );
  RUN_TEST( test_framebuffer_ops );
  RUN_TEST( test_missing_sequence_and_trace );
  RUN_TEST( test_real_bus_through_i2cbus );
  return UNITY_END();
}
