// test_vm.c – The code-block VM on WAMR (M23 contract §2.4, §2.5, §3 B): module rules R1–R7, calls and budgets,
// traps, every import through a fake host on the virtual clock, instances, limits and PSRAM accounting. The modules
// are sim/tests/vm/*.wat, converted to the checked-in .wasm by sim/tests/vm/build.sh; the large ones are made here.
// Also built with Emscripten and run under Node by sim/wasm/test-vm.sh, which reads the speed line.
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "base/mem.h"
#include "caznic_driver.h"
#include "hal/hal.h"
#include "hal_host.h"
#include "test_env.h"
#include "unity.h"
#include "vm/drvvm.h"

// What drv_poll of t_vm.wat does, selected by cz_param(0).
enum {
  kModeResult = 0,
  kModeForever,
  kModeCount,
  kModeLoadPastEnd,
  kModeUnreachable,
  kModeRecurse,
  kModeDelays,
  kModeBusWrites,
  kModeBadPointer,
  kModeMissingInput,
  kModeLongText,
  kModeOverXfer,
  kModeMaxXfer,
  kModeCounter,
  kModeTextAtEnd,
  kModeLongLog,
  kModeLongKey,
  kModeBadString,
};

enum { kMaxIo = 16, kPorts = 16, kLogs = 4 };

typedef struct {
  vm_io_t io;
  uint8_t w[CZ_XFER_MAX];
  bool    hasW;
  bool    hasR;
} io_rec_t;

// One fake host: what the module sees and what the host saw.
typedef struct {
  float    mode;
  float    arg;
  uint32_t ioWaitUs;  // each bus request first waits this long for the bus lock (not charged) ...
  uint32_t ioBusyUs;  // ... and then works this long (charged)
  uint64_t clockOffset;
  io_rec_t io[kMaxIo];
  int      ioN;
  vm_out_t out[kPorts];
  char     outText[kPorts][CZ_TEXT_MAX * 2];
  int      outN[kPorts];
  char     log[kLogs][kVmStrMax + 8];
  int      logN;
  char     getKey[32];
  char     setKey[32];
  uint8_t  setBuf[16];
  uint32_t setLen;
  int      storeCalls;
  uint32_t delayUs;
  int      delays;
} fake_t;

static fake_t  m_f;
static int32_t m_live;

// ---------------------------------------------------------------- the fake host

static int32_t fakeIo( void * t_ctx, vm_io_t * t_io ) {

  fake_t * f = t_ctx;
  int      k = f->ioN;
  if ( k < kMaxIo ) {

    io_rec_t * rec = &f->io[f->ioN++];
    rec->io        = *t_io;
    rec->hasW      = NULL != t_io->w;
    rec->hasR      = NULL != t_io->r;
    if ( t_io->w ) {

      memcpy( rec->w, t_io->w, t_io->wn );
    }
  }
  if ( t_io->r ) {

    for ( uint32_t i = 0; i < t_io->rn; ++i ) {

      t_io->r[i] = (uint8_t)( 0xA0 + i );
    }
  }
  halHostAdvanceUs( f->ioWaitUs + f->ioBusyUs );
  t_io->waitUs = f->ioWaitUs;
  return 100 + k;
}

static int32_t fakeIn( void * t_ctx, uint32_t t_port, vm_in_t * t_v ) {

  (void)t_ctx;
  if ( 99 == t_port ) {

    return VM_HOST_TRAP;
  }
  t_v->valid = 9 != t_port;
  t_v->num   = (float)t_port + 0.5f;
  t_v->bits  = 7 == t_port ? 0x89ABCDEFu : t_port;
  return 0;
}

static int32_t fakeOut( void * t_ctx, uint32_t t_port, const vm_out_t * t_v ) {

  fake_t * f = t_ctx;
  if ( t_port >= kPorts ) {

    return VM_HOST_TRAP;
  }
  f->out[t_port] = *t_v;
  f->outN[t_port]++;
  if ( VM_OUT_TEXT == t_v->kind ) {

    snprintf( f->outText[t_port], sizeof f->outText[t_port], "%s", t_v->text );
    f->out[t_port].text = f->outText[t_port];
  }
  return 0;
}

static int32_t fakeParam( void * t_ctx, uint32_t t_index, float * t_num, char * t_text, uint32_t t_cap ) {

  fake_t * f = t_ctx;
  if ( t_text ) {

    if ( 15 != t_index ) {

      return VM_HOST_TRAP;
    }
    snprintf( t_text, t_cap, "%s", "abcdef" );
    return 6;
  }
  switch ( t_index ) {

  case 0:  *t_num = f->mode; return 0;
  case 1:  *t_num = f->arg; return 0;
  case 13: *t_num = 2.25f; return 0;
  default: return VM_HOST_TRAP;
  }
}

static bool fakeArmed( void * t_ctx ) {

  (void)t_ctx;
  return true;
}

static void fakeLog( void * t_ctx, const char * t_line ) {

  fake_t * f = t_ctx;
  if ( f->logN < kLogs ) {

    snprintf( f->log[f->logN++], sizeof f->log[0], "%s", t_line );
  }
}

static int32_t fakeStoreGet( void * t_ctx, const char * t_key, uint8_t * t_buf, uint32_t t_cap ) {

  fake_t * f = t_ctx;
  f->storeCalls++;
  snprintf( f->getKey, sizeof f->getKey, "%s", t_key );
  memcpy( t_buf, "WXYZ", t_cap < 4 ? t_cap : 4 );
  return 4;
}

static int32_t fakeStoreSet( void * t_ctx, const char * t_key, const uint8_t * t_buf, uint32_t t_len ) {

  fake_t * f = t_ctx;
  f->storeCalls++;
  snprintf( f->setKey, sizeof f->setKey, "%s", t_key );
  f->setLen = t_len;
  memcpy( f->setBuf, t_buf, t_len < sizeof f->setBuf ? t_len : sizeof f->setBuf );
  return CZ_OK;
}

static uint64_t fakeNowUs( void * t_ctx ) {

  fake_t * f = t_ctx;
  return halNowUs() + f->clockOffset;
}

static void fakeDelayUs( void * t_ctx, uint32_t t_us ) {

  fake_t * f = t_ctx;
  f->delayUs += t_us;
  f->delays++;
  halHostAdvanceUs( t_us );
}

static const vm_host_t kHost = {
  .io       = fakeIo,
  .in       = fakeIn,
  .out      = fakeOut,
  .param    = fakeParam,
  .armed    = fakeArmed,
  .log      = fakeLog,
  .storeGet = fakeStoreGet,
  .storeSet = fakeStoreSet,
  .nowUs    = fakeNowUs,
  .delayUs  = fakeDelayUs,
};

// ---------------------------------------------------------------- helpers

static vm_module_t * load( const char * t_name, vm_result_t * t_res ) {

  char   path[96];
  size_t len;
  snprintf( path, sizeof path, "sim/tests/vm/%s.wasm", t_name );
  char *        bytes = testReadFile( path, &len );
  vm_module_t * m     = vmModuleLoad( (const uint8_t *)bytes, len, t_res );
  memFree( bytes );
  return m;
}

static void expectInvalid( const char * t_name, const char * t_msg ) {

  vm_result_t r;
  TEST_ASSERT_NULL_MESSAGE( load( t_name, &r ), t_name );
  TEST_ASSERT_EQUAL_STRING_MESSAGE( "invalid", vmStatusName( r.status ), r.msg );
  TEST_ASSERT_NOT_NULL_MESSAGE( strstr( r.msg, t_msg ), r.msg );
}

// t_vm.wat with a fresh instance on m_f.
static vm_inst_t * vmInst( vm_module_t ** t_m ) {

  vm_result_t r;
  *t_m = load( "t_vm", &r );
  TEST_ASSERT_NOT_NULL_MESSAGE( *t_m, r.msg );
  vm_inst_t * i = vmInstNew( *t_m, &kHost, &m_f, &r );
  TEST_ASSERT_NOT_NULL_MESSAGE( i, r.msg );
  return i;
}

static vm_status_t poll( vm_inst_t * t_i, int t_mode, vm_result_t * t_r ) {

  m_f.mode = (float)t_mode;
  return vmCall( t_i, VM_FN_POLL, t_r );
}

// Runs one mode on a fresh instance of t_vm.wat and frees everything again.
static vm_status_t pollOnce( int t_mode, vm_result_t * t_r ) {

  vm_module_t * m;
  vm_inst_t *   i = vmInst( &m );
  vm_status_t   s = poll( i, t_mode, t_r );
  vmInstFree( i );
  vmModuleFree( m );
  return s;
}

static void assertMsg( const char * t_want, const vm_result_t * t_r ) {

  TEST_ASSERT_NOT_NULL_MESSAGE( strstr( t_r->msg, t_want ), t_r->msg );
}

// Modules of almost kVmWasmMax bytes that are nearly all code, which the fast interpreter re-encodes: cz_abi, then
// drv_init, drv_poll and 96 more functions of 1986 bytes. kShapeTypical repeats a 20-byte block like compiled C (add,
// mask, load, mul; constants and local accesses fold into operands). kShapeDense is a chain of i32.eqz, one byte each
// in wasm and 8 bytes re-encoded: the most PSRAM per wasm byte.
typedef enum { kShapeTypical, kShapeDense } shape_t;

typedef struct {
  uint8_t * p;
  size_t    n;
} buf_t;

static void put( buf_t * t_b, uint8_t t_v ) { t_b->p[t_b->n++] = t_v; }

static void putLeb( buf_t * t_b, uint32_t t_v ) {

  do {

    uint8_t b = t_v & 0x7F;
    t_v >>= 7;
    put( t_b, (uint8_t)( b | ( t_v ? 0x80 : 0 ) ) );
  } while ( t_v );
}

static void putBytes( buf_t * t_b, const void * t_v, size_t t_n ) {

  memcpy( t_b->p + t_b->n, t_v, t_n );
  t_b->n += t_n;
}

static void putName( buf_t * t_b, const char * t_s ) {

  putLeb( t_b, (uint32_t)strlen( t_s ) );
  putBytes( t_b, t_s, strlen( t_s ) );
}

static uint8_t * bigModule( shape_t t_shape, size_t * t_len, uint32_t * t_codeBytes ) {

  enum { kBlocks = 99, kBody = 3 + kBlocks * 20 + 3, kFuncs = 99 };
  static const uint8_t kHead[]  = { 0, 'a', 's', 'm', 1, 0, 0, 0 };
  static const uint8_t kBlock[] = { 0x20, 0x00, 0x41, 0xD2, 0x09, 0x6A, 0x22, 0x00, 0x41, 0xFF,
                                    0x1F, 0x71, 0x28, 0x02, 0x10, 0x41, 0x05, 0x6C, 0x21, 0x00 };
  uint8_t              eqz[20];
  memset( eqz, 0x45, sizeof eqz );
  buf_t b = { memAlloc( kVmWasmMax, MEM_BIG ), 0 };
  TEST_ASSERT_NOT_NULL( b.p );
  putBytes( &b, kHead, sizeof kHead );
  put( &b, 1 );  // type: () -> i32
  putLeb( &b, 5 );
  putBytes( &b, (const uint8_t[]){ 1, 0x60, 0, 1, 0x7F }, 5 );
  put( &b, 3 );  // functions
  putLeb( &b, 1 + kFuncs );
  put( &b, kFuncs );
  for ( int k = 0; k < kFuncs; ++k ) {

    put( &b, 0 );
  }
  put( &b, 5 );  // memory 2 2
  putLeb( &b, 4 );
  putBytes( &b, (const uint8_t[]){ 1, 1, 2, 2 }, 4 );
  put( &b, 7 );  // exports
  putLeb( &b, 1 + 3 * 3 + 6 + 8 + 8 );
  put( &b, 3 );
  static const char * const kNames[] = { "cz_abi", "drv_init", "drv_poll" };
  for ( int k = 0; k < 3; ++k ) {

    putName( &b, kNames[k] );
    put( &b, 0 );
    put( &b, (uint8_t)k );
  }
  size_t codeAt = b.n;
  put( &b, 10 );  // code
  putLeb( &b, 1 + 5 + ( kFuncs - 1 ) * ( 2 + kBody ) );
  put( &b, kFuncs );
  putLeb( &b, 4 );
  putBytes( &b, (const uint8_t[]){ 0, 0x41, 1, 0x0B }, 4 );  // cz_abi: return 1
  for ( int k = 1; k < kFuncs; ++k ) {

    putLeb( &b, kBody );
    putBytes( &b, (const uint8_t[]){ 1, 1, 0x7F }, 3 );  // one i32 local
    if ( kShapeDense == t_shape ) {

      putBytes( &b, (const uint8_t[]){ 0x20, 0x00 }, 2 );  // local.get 0, then i32.eqz ...
    }
    for ( int j = 0; j < kBlocks; ++j ) {

      putBytes( &b, kShapeDense == t_shape ? eqz : kBlock, sizeof kBlock );
    }
    if ( kShapeDense == t_shape ) {

      put( &b, 0x0B );
    }
    else {

      putBytes( &b, (const uint8_t[]){ 0x20, 0x00, 0x0B }, 3 );
    }
  }
  TEST_ASSERT_TRUE( b.n <= kVmWasmMax && b.n > kVmWasmMax - 4096 );
  *t_len       = b.n;
  *t_codeBytes = (uint32_t)( b.n - codeAt );
  return b.p;
}

// ---------------------------------------------------------------- fixture

void setUp( void ) {

  testEnvBase();
  memset( &m_f, 0, sizeof m_f );
  m_live = memLiveBlocks();
}

void tearDown( void ) {

  halHostFailAllocAfter( -1 );
  vmShutdown();
  TEST_ASSERT_EQUAL_UINT32_MESSAGE( 0, vmHeapUsed(), "VM memory left after vmShutdown" );
  TEST_ASSERT_EQUAL_INT32_MESSAGE( m_live, memLiveBlocks(), "memory blocks leaked" );
}

// ---------------------------------------------------------------- rejections

static void test_rejects_start_section( void ) { expectInvalid( "r_start", "start function not allowed" ); }

static void test_rejects_memory_not_two_pages( void ) {

  expectInvalid( "r_mem_one_page", "memory must be exactly 2 pages" );
}

static void test_rejects_growable_memory( void ) {

  expectInvalid( "r_mem_growable", "memory must be exactly 2 pages" );
}

static void test_rejects_imported_memory( void ) {

  expectInvalid( "r_mem_imported", "import cz.memory: only functions can be imported" );
}

static void test_rejects_unknown_import( void ) { expectInvalid( "r_unknown_import", "unknown import cz.foo" ); }

static void test_rejects_wrong_import_type( void ) {

  expectInvalid( "r_wrong_import_type", "import cz.in: wrong type" );
}

static void test_rejects_missing_export( void ) { expectInvalid( "r_missing_export", "missing export drv_poll" ); }

static void test_rejects_wrong_abi( void ) {

  expectInvalid( "r_wrong_abi", "cz_abi() returned 2, expected 1" );
  expectInvalid( "r_abi_import", "cz_abi(): cz_param: not available while the module is checked" );
}

static void test_rejects_bulk_memory( void ) { expectInvalid( "r_bulk_memory", "opcode" ); }

static void test_rejects_post_instantiate( void ) {

  expectInvalid( "r_post_instantiate", "export __post_instantiate not allowed" );
}

static void test_rejects_bad_header_and_size( void ) {

  vm_result_t r;
  TEST_ASSERT_NULL( vmModuleLoad( (const uint8_t *)"\0asm\2\0\0\0", 8, &r ) );
  TEST_ASSERT_EQUAL( VM_INVALID, r.status );
  assertMsg( "not a wasm module", &r );
  TEST_ASSERT_NULL( vmModuleLoad( NULL, 0, &r ) );
  TEST_ASSERT_EQUAL( VM_INVALID, r.status );
  // R1: one byte above kVmWasmMax, checked before anything else
  uint8_t * big = memCalloc( kVmWasmMax + 1, MEM_BIG );
  memcpy( big, "\0asm\1\0\0\0", 8 );
  TEST_ASSERT_NULL( vmModuleLoad( big, kVmWasmMax + 1, &r ) );
  TEST_ASSERT_EQUAL( VM_INVALID, r.status );
  assertMsg( "more than 196608", &r );
  memFree( big );
  // a section running past the end
  TEST_ASSERT_NULL( vmModuleLoad( (const uint8_t *)"\0asm\1\0\0\0\1\x10\0", 11, &r ) );
  TEST_ASSERT_EQUAL( VM_INVALID, r.status );
  assertMsg( "malformed section 1", &r );
}

// ---------------------------------------------------------------- feature acceptance

static void test_accepts_sign_ext_and_sat_trunc( void ) {

  vm_result_t   r;
  vm_module_t * m = load( "a_features", &r );
  TEST_ASSERT_NOT_NULL_MESSAGE( m, r.msg );
  vm_inst_t * i = vmInstNew( m, &kHost, &m_f, &r );
  TEST_ASSERT_NOT_NULL( i );
  TEST_ASSERT_EQUAL( VM_OK, vmCall( i, VM_FN_POLL, &r ) );
  TEST_ASSERT_EQUAL_INT32( 2147483523, r.ret );
  TEST_ASSERT_EQUAL( VM_OK, vmCall( i, VM_FN_POLL, &r ) );
  TEST_ASSERT_EQUAL_INT32( 2147483524, r.ret );  // the mutable global keeps its value between calls
  vmInstFree( i );
  vmModuleFree( m );
}

// ---------------------------------------------------------------- calls and budgets

static void test_calls_and_results( void ) {

  vm_module_t * m;
  vm_inst_t *   i = vmInst( &m );
  vm_result_t   r;
  TEST_ASSERT_TRUE( vmAvailable() );
  TEST_ASSERT_TRUE( vmModuleHas( m, VM_FN_DETECT ) );
  TEST_ASSERT_TRUE( vmModuleHas( m, VM_FN_INIT ) );
  TEST_ASSERT_TRUE( vmModuleHas( m, VM_FN_POLL ) );
  TEST_ASSERT_TRUE( vmModuleHas( m, VM_FN_STOP ) );
  TEST_ASSERT_FALSE( vmModuleHas( m, VM_FN_WRITE ) );
  TEST_ASSERT_FALSE( vmModuleHas( m, VM_FN_SAFE ) );
  TEST_ASSERT_FALSE( vmModuleHas( NULL, VM_FN_INIT ) );
  TEST_ASSERT_EQUAL( VM_OK, vmCall( i, VM_FN_DETECT, &r ) );
  TEST_ASSERT_EQUAL_INT32( CZ_ERR_CHECK, r.ret );  // a negative result is still VM_OK
  TEST_ASSERT_EQUAL( VM_OK, vmCall( i, VM_FN_INIT, &r ) );
  TEST_ASSERT_EQUAL_INT32( 42, r.ret );
  TEST_ASSERT_EQUAL_STRING( "", r.msg );
  TEST_ASSERT_TRUE( r.insns > 0 && r.insns < 10 );
  TEST_ASSERT_EQUAL( VM_OK, poll( i, kModeResult, &r ) );
  TEST_ASSERT_EQUAL_INT32( 7, r.ret );
  TEST_ASSERT_EQUAL_UINT32( 0, r.hostUs );
  TEST_ASSERT_EQUAL( VM_OK, vmCall( i, VM_FN_STOP, &r ) );
  TEST_ASSERT_EQUAL_INT32( 0, r.ret );
  // results without a t_res, and calls on nothing
  TEST_ASSERT_EQUAL( VM_OK, vmCall( i, VM_FN_INIT, NULL ) );
  TEST_ASSERT_EQUAL( VM_DEAD, vmCall( NULL, VM_FN_INIT, &r ) );
  TEST_ASSERT_EQUAL( VM_MISSING, vmCall( i, VM_FN_COUNT, &r ) );
  vmInstFree( i );
  vmModuleFree( m );
  vmInstFree( NULL );
  vmModuleFree( NULL );
}

static void test_missing_optional_export( void ) {

  vm_module_t * m;
  vm_inst_t *   i = vmInst( &m );
  vm_result_t   r;
  TEST_ASSERT_EQUAL( VM_MISSING, vmCall( i, VM_FN_WRITE, &r ) );
  TEST_ASSERT_EQUAL( VM_MISSING, r.status );
  TEST_ASSERT_EQUAL_STRING( "", r.msg );
  TEST_ASSERT_EQUAL( VM_MISSING, vmCall( i, VM_FN_SAFE, &r ) );
  TEST_ASSERT_EQUAL( VM_OK, poll( i, kModeResult, &r ) );  // a missing export does not end the instance
  vmInstFree( i );
  vmModuleFree( m );
}

static void test_loop_hits_instruction_budget( void ) {

  vm_module_t * m;
  vm_inst_t *   i = vmInst( &m );
  vm_result_t   r;
  TEST_ASSERT_EQUAL( VM_BUDGET_INSNS, poll( i, kModeForever, &r ) );
  TEST_ASSERT_EQUAL_STRING( "2000000 instructions", r.msg );
  TEST_ASSERT_EQUAL_UINT32( g_vmBudget[VM_FN_POLL].insns, r.insns );
  TEST_ASSERT_EQUAL_STRING( "budget", vmStatusName( r.status ) );
  vmInstFree( i );
  vmModuleFree( m );
}

static void test_dead_after_budget( void ) {

  vm_module_t * m;
  vm_inst_t *   i = vmInst( &m );
  vm_result_t   r;
  TEST_ASSERT_EQUAL( VM_BUDGET_INSNS, poll( i, kModeForever, &r ) );
  TEST_ASSERT_EQUAL( VM_DEAD, poll( i, kModeResult, &r ) );
  assertMsg( "2000000 instructions", &r );  // why it ended
  TEST_ASSERT_EQUAL( VM_DEAD, vmCall( i, VM_FN_INIT, &r ) );
  TEST_ASSERT_EQUAL( VM_DEAD, vmCall( i, VM_FN_WRITE, &r ) );  // dead before missing
  // a new instance of the same module runs again
  vm_inst_t * j = vmInstNew( m, &kHost, &m_f, &r );
  TEST_ASSERT_NOT_NULL( j );
  TEST_ASSERT_EQUAL( VM_OK, poll( j, kModeResult, &r ) );
  vmInstFree( j );
  vmInstFree( i );
  vmModuleFree( m );
}

static void test_insns_reported( void ) {

  vm_module_t * m;
  vm_inst_t *   i = vmInst( &m );
  vm_result_t   r;
  m_f.arg = 10000;
  TEST_ASSERT_EQUAL( VM_OK, poll( i, kModeCount, &r ) );
  TEST_ASSERT_EQUAL_INT32( 3 * ( 9999 * 10000 / 2 ), r.ret );
  uint32_t a = r.insns;
  m_f.arg    = 20000;
  TEST_ASSERT_EQUAL( VM_OK, poll( i, kModeCount, &r ) );
  uint32_t b = r.insns;
  // the loop is 6 dispatches per iteration (t_vm.wat $count); the rest of the call is a few dozen
  double perIteration = ( b - a ) / 10000.0;
  printf( "test_vm: counted loop: %u and %u instructions, %.3f per iteration\n", (unsigned)a, (unsigned)b,
          perIteration );
  TEST_ASSERT_DOUBLE_WITHIN( 6 * 0.02, 6.0, perIteration );
  TEST_ASSERT_DOUBLE_WITHIN( 60000 * 0.02, 60000.0, (double)a );
  vmInstFree( i );
  vmModuleFree( m );
}

static void test_import_time_budget( void ) {

  vm_result_t r;
  TEST_ASSERT_EQUAL( VM_BUDGET_TIME, pollOnce( kModeDelays, &r ) );
  TEST_ASSERT_EQUAL_STRING( "import time over 150 ms", r.msg );
  TEST_ASSERT_EQUAL_INT( 8, m_f.delays );  // 7 x 20 ms fit into 150 ms, the 8th does not
  TEST_ASSERT_EQUAL_UINT32( 160000, r.hostUs );
  TEST_ASSERT_EQUAL_STRING( "budget", vmStatusName( r.status ) );
}

static void test_bus_wait_not_charged( void ) {

  vm_result_t r;
  m_f.ioWaitUs = 30000;  // 8 x 30 ms waiting for the bus lock: far over 150 ms, but not charged
  m_f.ioBusyUs = 100;
  uint64_t t0  = halNowUs();
  TEST_ASSERT_EQUAL( VM_OK, pollOnce( kModeBusWrites, &r ) );
  TEST_ASSERT_EQUAL_INT32( 8 * 100 + 28, r.ret );
  TEST_ASSERT_EQUAL_UINT32( 800, r.hostUs );
  TEST_ASSERT_TRUE( halNowUs() - t0 >= 8 * 30100 );
}

// ---------------------------------------------------------------- traps

static void test_out_of_bounds_traps( void ) {

  vm_result_t r;
  TEST_ASSERT_EQUAL( VM_TRAP, pollOnce( kModeLoadPastEnd, &r ) );
  TEST_ASSERT_EQUAL_STRING( "out of bounds memory access", r.msg );
}

static void test_unreachable_traps( void ) {

  vm_result_t r;
  TEST_ASSERT_EQUAL( VM_TRAP, pollOnce( kModeUnreachable, &r ) );
  TEST_ASSERT_EQUAL_STRING( "unreachable", r.msg );
}

static void test_stack_overflow_traps( void ) {

  vm_module_t * m;
  vm_inst_t *   i = vmInst( &m );
  vm_result_t   r;
  TEST_ASSERT_EQUAL( VM_TRAP, poll( i, kModeRecurse, &r ) );
  assertMsg( "stack overflow", &r );
  TEST_ASSERT_EQUAL( VM_DEAD, poll( i, kModeResult, &r ) );
  vmInstFree( i );
  vmModuleFree( m );
}

static void test_bad_pointer_traps( void ) {

  vm_result_t r;
  TEST_ASSERT_EQUAL( VM_TRAP, pollOnce( kModeBadPointer, &r ) );
  TEST_ASSERT_EQUAL_STRING( "cz_i2c_write: pointer out of range", r.msg );
  TEST_ASSERT_EQUAL_INT( 0, m_f.ioN );  // the host never saw it
  TEST_ASSERT_EQUAL( VM_TRAP, pollOnce( kModeBadString, &r ) );
  TEST_ASSERT_EQUAL_STRING( "cz_log: pointer out of range", r.msg );
  TEST_ASSERT_EQUAL_INT( 0, m_f.logN );
}

static void test_host_trap_request( void ) {

  vm_result_t r;
  TEST_ASSERT_EQUAL( VM_TRAP, pollOnce( kModeMissingInput, &r ) );
  TEST_ASSERT_EQUAL_STRING( "cz_in: no input 99", r.msg );
  TEST_ASSERT_EQUAL_STRING( "trap", vmStatusName( r.status ) );
}

static void test_unterminated_text_traps( void ) {

  vm_result_t r;
  TEST_ASSERT_EQUAL( VM_TRAP, pollOnce( kModeLongText, &r ) );
  TEST_ASSERT_EQUAL_STRING( "cz_out_text: text not terminated within 256 bytes", r.msg );
  TEST_ASSERT_EQUAL( VM_TRAP, pollOnce( kModeTextAtEnd, &r ) );  // running into the end of memory
  TEST_ASSERT_EQUAL_STRING( "cz_out_text: text not terminated within 256 bytes", r.msg );
  TEST_ASSERT_EQUAL_INT( 0, m_f.outN[0] );
  // cz_log cuts instead
  TEST_ASSERT_EQUAL( VM_OK, pollOnce( kModeLongLog, &r ) );
  TEST_ASSERT_EQUAL_INT( 1, m_f.logN );
  TEST_ASSERT_EQUAL_size_t( kVmStrMax, strlen( m_f.log[0] ) );
  TEST_ASSERT_EQUAL_CHAR( 'A', m_f.log[0][kVmStrMax - 1] );
  // a store key is refused
  TEST_ASSERT_EQUAL( VM_OK, pollOnce( kModeLongKey, &r ) );
  TEST_ASSERT_EQUAL_INT32( CZ_ERR_ARGS, r.ret );
  TEST_ASSERT_EQUAL_INT( 0, m_f.storeCalls );
}

// ---------------------------------------------------------------- imports

static void assertIo( int t_k, uint8_t t_kind, uint32_t t_wn, uint32_t t_rn ) {

  char why[32];
  snprintf( why, sizeof why, "io %d", t_k );
  TEST_ASSERT_EQUAL_UINT8_MESSAGE( t_kind, m_f.io[t_k].io.kind, why );
  TEST_ASSERT_EQUAL_UINT32_MESSAGE( t_wn, m_f.io[t_k].io.wn, why );
  TEST_ASSERT_EQUAL_UINT32_MESSAGE( t_rn, m_f.io[t_k].io.rn, why );
}

static void test_every_import_reaches_host( void ) {

  vm_result_t   r;
  vm_module_t * m = load( "t_imports", &r );
  TEST_ASSERT_NOT_NULL_MESSAGE( m, r.msg );
  vm_inst_t * i = vmInstNew( m, &kHost, &m_f, &r );
  TEST_ASSERT_NOT_NULL( i );
  m_f.clockOffset = 0x100000005ull - halNowUs();  // cz_micros needs all 64 bits
  TEST_ASSERT_EQUAL_MESSAGE( VM_OK, vmCall( i, VM_FN_INIT, &r ), r.msg );
  // bus: the results 100 + k came back as i32 (sum), the arguments arrived
  TEST_ASSERT_EQUAL_INT32( 9 * 100 + 36, r.ret );
  TEST_ASSERT_EQUAL_INT( 9, m_f.ioN );
  assertIo( 0, VM_IO_I2C_WRITE, 2, 0 );
  TEST_ASSERT_EQUAL_HEX8_ARRAY( ( (const uint8_t[]){ 0x11, 0x22 } ), m_f.io[0].w, 2 );
  TEST_ASSERT_FALSE( m_f.io[0].hasR );
  assertIo( 1, VM_IO_I2C_READ, 0, 3 );
  TEST_ASSERT_TRUE( m_f.io[1].hasR );
  TEST_ASSERT_FALSE( m_f.io[1].hasW );
  assertIo( 2, VM_IO_I2C_WRITE_READ, 2, 2 );
  TEST_ASSERT_EQUAL_HEX8_ARRAY( ( (const uint8_t[]){ 0x11, 0x22 } ), m_f.io[2].w, 2 );
  assertIo( 3, VM_IO_I2C_AUX, 1, 1 );
  TEST_ASSERT_EQUAL_HEX8( 0x51, m_f.io[3].io.addr );
  TEST_ASSERT_EQUAL_HEX8( 0x11, m_f.io[3].w[0] );
  assertIo( 4, VM_IO_SPI, 2, 2 );
  TEST_ASSERT_EQUAL_UINT32( CZ_SPI_KEEP_CS, m_f.io[4].io.flags );
  TEST_ASSERT_TRUE( m_f.io[4].hasW && m_f.io[4].hasR );
  assertIo( 5, VM_IO_SPI, 2, 2 );  // pointer 0 is NULL for both directions
  TEST_ASSERT_FALSE( m_f.io[5].hasW || m_f.io[5].hasR );
  TEST_ASSERT_EQUAL_UINT32( 0, m_f.io[5].io.flags );
  assertIo( 6, VM_IO_UART_WRITE, 3, 0 );  // what the host wrote into the cz_i2c_read buffer
  TEST_ASSERT_EQUAL_HEX8_ARRAY( ( (const uint8_t[]){ 0xA0, 0xA1, 0xA2 } ), m_f.io[6].w, 3 );
  assertIo( 7, VM_IO_UART_READ, 0, 8 );
  TEST_ASSERT_EQUAL_UINT32( 50, m_f.io[7].io.timeoutMs );
  assertIo( 8, VM_IO_UART_AVAILABLE, 0, 0 );
  // ports: f32 both ways, bool normalised, color masked, text, invalid
  TEST_ASSERT_EQUAL_UINT8( VM_OUT_NUM, m_f.out[0].kind );
  TEST_ASSERT_EQUAL_FLOAT( 3.5f, m_f.out[0].num );
  TEST_ASSERT_EQUAL_UINT8( VM_OUT_BOOL, m_f.out[1].kind );
  TEST_ASSERT_EQUAL_UINT32( 1, m_f.out[1].bits );
  TEST_ASSERT_EQUAL_UINT8( VM_OUT_COLOR, m_f.out[2].kind );
  TEST_ASSERT_EQUAL_HEX32( 0xABCDEF, m_f.out[2].bits );
  TEST_ASSERT_EQUAL_UINT32( 0, m_f.out[3].bits );  // cz_in_valid of an invalid input
  TEST_ASSERT_EQUAL_UINT8( VM_OUT_TEXT, m_f.out[4].kind );
  TEST_ASSERT_EQUAL_STRING( "hello", m_f.out[4].text );
  TEST_ASSERT_EQUAL_UINT8( VM_OUT_INVALID, m_f.out[5].kind );
  // parameters
  TEST_ASSERT_EQUAL_FLOAT( 2.25f, m_f.out[6].num );
  TEST_ASSERT_EQUAL_UINT32( 6, m_f.out[7].bits );
  TEST_ASSERT_EQUAL_STRING( "abcdef", m_f.out[8].text );
  // time: cz_micros as 8 little-endian bytes in the store, cz_millis, cz_delay_us
  TEST_ASSERT_EQUAL_STRING( "k2", m_f.setKey );
  TEST_ASSERT_EQUAL_UINT32( 8, m_f.setLen );
  TEST_ASSERT_EQUAL_HEX8_ARRAY( ( (const uint8_t[]){ 5, 0, 0, 0, 1, 0, 0, 0 } ), m_f.setBuf, 8 );
  TEST_ASSERT_EQUAL_UINT32( 0x100000005ull / 1000, m_f.out[9].bits );
  TEST_ASSERT_EQUAL_UINT32( 1234, m_f.delayUs );
  TEST_ASSERT_EQUAL_UINT32( 1, m_f.out[10].bits );  // cz_armed
  // log and store
  TEST_ASSERT_EQUAL_INT( 2, m_f.logN );
  TEST_ASSERT_EQUAL_STRING( "hi there", m_f.log[0] );
  TEST_ASSERT_EQUAL_STRING( "WXYZ", m_f.log[1] );  // what cz_store_get copied
  TEST_ASSERT_EQUAL_UINT32( CZ_OK, m_f.out[11].bits );
  TEST_ASSERT_EQUAL_UINT32( 4, m_f.out[12].bits );
  TEST_ASSERT_EQUAL_STRING( "k1", m_f.getKey );
  // only cz_delay_us advanced the clock: that is all the import time
  TEST_ASSERT_EQUAL_UINT32( 1234, r.hostUs );
  vmInstFree( i );
  vmModuleFree( m );
}

static void test_xfer_over_256_is_args( void ) {

  vm_result_t r;
  TEST_ASSERT_EQUAL( VM_OK, pollOnce( kModeOverXfer, &r ) );
  TEST_ASSERT_EQUAL_INT32( 7 * CZ_ERR_ARGS, r.ret );
  TEST_ASSERT_EQUAL_INT( 0, m_f.ioN );  // the host was never asked
  TEST_ASSERT_EQUAL( VM_OK, pollOnce( kModeMaxXfer, &r ) );
  TEST_ASSERT_EQUAL_INT32( 100, r.ret );
  TEST_ASSERT_EQUAL_INT( 1, m_f.ioN );
  TEST_ASSERT_EQUAL_UINT32( CZ_XFER_MAX, m_f.io[0].io.wn );
}

// ---------------------------------------------------------------- instances and memory

static void test_instances_isolated( void ) {

  vm_module_t * m;
  vm_inst_t *   a = vmInst( &m );
  fake_t        other;
  memset( &other, 0, sizeof other );
  other.mode    = kModeCounter;
  vm_result_t r;
  vm_inst_t * b = vmInstNew( m, &kHost, &other, &r );
  TEST_ASSERT_NOT_NULL( b );
  for ( int k = 1; k <= 3; ++k ) {

    TEST_ASSERT_EQUAL( VM_OK, poll( a, kModeCounter, &r ) );
    TEST_ASSERT_EQUAL_INT32( k, r.ret );
  }
  TEST_ASSERT_EQUAL( VM_OK, vmCall( b, VM_FN_POLL, &r ) );
  TEST_ASSERT_EQUAL_INT32( 1, r.ret );  // its own memory
  // a trap ends only its own instance
  TEST_ASSERT_EQUAL( VM_TRAP, poll( a, kModeUnreachable, &r ) );
  TEST_ASSERT_EQUAL( VM_OK, vmCall( b, VM_FN_POLL, &r ) );
  TEST_ASSERT_EQUAL_INT32( 2, r.ret );
  TEST_ASSERT_EQUAL( VM_DEAD, poll( a, kModeCounter, &r ) );
  vmInstFree( a );
  vmInstFree( b );
  vmModuleFree( m );
}

static void test_heap_accounting( void ) {

  TEST_ASSERT_EQUAL_UINT32( 0, vmHeapUsed() );
  TEST_ASSERT_EQUAL( ERR_OK, vmInit() );
  TEST_ASSERT_EQUAL( ERR_OK, vmInit() );  // idempotent
  size_t        base = vmHeapUsed();
  vm_result_t   r;
  vm_module_t * m = load( "t_vm", &r );
  TEST_ASSERT_NOT_NULL( m );
  size_t loaded = vmHeapUsed();
  TEST_ASSERT_TRUE( loaded > base );
  vm_inst_t * a = vmInstNew( m, &kHost, &m_f, &r );
  TEST_ASSERT_NOT_NULL( a );
  size_t one = vmHeapUsed();
  TEST_ASSERT_TRUE( one - loaded >= 128 * 1024 );
  vm_inst_t * b = vmInstNew( m, &kHost, &m_f, &r );
  TEST_ASSERT_NOT_NULL( b );
  TEST_ASSERT_TRUE( vmHeapUsed() - one >= 128 * 1024 );
  printf( "test_vm: runtime %u B, t_vm.wasm module %u B, instance %u B (wasm stack %u B)\n", (unsigned)base,
          (unsigned)( loaded - base ), (unsigned)( one - loaded ), 16u * 1024 );
  vmInstFree( a );
  vmInstFree( b );
  TEST_ASSERT_EQUAL_UINT32( loaded, vmHeapUsed() );
  vmModuleFree( m );
  TEST_ASSERT_EQUAL_UINT32( base, vmHeapUsed() );
  vmShutdown();
  TEST_ASSERT_EQUAL_UINT32( 0, vmHeapUsed() );
  TEST_ASSERT_EQUAL_INT32( m_live, memLiveBlocks() );
  // after vmShutdown the VM starts again on demand
  m = load( "t_vm", &r );
  TEST_ASSERT_NOT_NULL_MESSAGE( m, r.msg );
  vmModuleFree( m );
}

static void test_limits_5_modules_7_instances( void ) {

  vm_module_t * m[kVmMaxModules];
  vm_inst_t *   i[kVmMaxInstances];
  vm_result_t   r;
  for ( int k = 0; k < kVmMaxModules; ++k ) {

    m[k] = load( "t_vm", &r );
    TEST_ASSERT_NOT_NULL_MESSAGE( m[k], r.msg );
  }
  TEST_ASSERT_NULL( load( "t_vm", &r ) );
  TEST_ASSERT_EQUAL( VM_NO_MEMORY, r.status );
  TEST_ASSERT_EQUAL_STRING( "more than 5 modules", r.msg );
  for ( int k = 0; k < kVmMaxInstances; ++k ) {

    i[k] = vmInstNew( m[k % kVmMaxModules], &kHost, &m_f, &r );
    TEST_ASSERT_NOT_NULL_MESSAGE( i[k], r.msg );
  }
  TEST_ASSERT_NULL( vmInstNew( m[0], &kHost, &m_f, &r ) );
  TEST_ASSERT_EQUAL( VM_NO_MEMORY, r.status );
  TEST_ASSERT_EQUAL_STRING( "more than 7 instances", r.msg );
  // every instance runs; a freed slot is used again
  for ( int k = 0; k < kVmMaxInstances; ++k ) {

    TEST_ASSERT_EQUAL( VM_OK, poll( i[k], kModeResult, &r ) );
  }
  vmInstFree( i[3] );
  i[3] = vmInstNew( m[1], &kHost, &m_f, &r );
  TEST_ASSERT_NOT_NULL( i[3] );
  // R7's temporary instance is not one of the 7: a module loads while all 7 are in use
  vmInstFree( i[4] );
  vmModuleFree( m[4] );
  m[4] = load( "t_vm", &r );
  TEST_ASSERT_NOT_NULL_MESSAGE( m[4], r.msg );
  for ( int k = 0; k < kVmMaxInstances; ++k ) {

    vmInstFree( k == 4 ? NULL : i[k] );
  }
  for ( int k = 0; k < kVmMaxModules; ++k ) {

    vmModuleFree( m[k] );
  }
}

// PSRAM of maximal modules and of instances, for the record (contract §5 item 5), and whether 4 typical maximal
// modules and 7 instances fit into kVmHeapMax in either order: all modules first, or the 4th module last.
static void test_psram_figures( void ) {

  vm_module_t * m[kVmMaxModules];
  vm_inst_t *   i[kVmMaxInstances];
  vm_result_t   r;
  TEST_ASSERT_EQUAL( ERR_OK, vmInit() );
  size_t base = vmHeapUsed();
  for ( shape_t shape = kShapeTypical; shape <= kShapeDense; ++shape ) {

    size_t    len;
    uint32_t  code;
    uint8_t * big = bigModule( shape, &len, &code );
    m[0]          = vmModuleLoad( big, len, &r );
    TEST_ASSERT_NOT_NULL_MESSAGE( m[0], r.msg );
    size_t module = vmHeapUsed() - base;
    i[0]          = vmInstNew( m[0], &kHost, &m_f, &r );
    TEST_ASSERT_NOT_NULL_MESSAGE( i[0], r.msg );
    size_t inst = vmHeapUsed() - base - module;
    printf( "test_vm: %s %u B module (%u B code): %u B loaded, %u B per instance\n",
            kShapeDense == shape ? "dense" : "typical", (unsigned)len, (unsigned)code, (unsigned)module,
            (unsigned)inst );
    vmInstFree( i[0] );
    vmModuleFree( m[0] );
    if ( kShapeTypical == shape ) {

      // 4 modules, then 7 instances
      int nm = 0;
      int ni = 0;
      while ( nm < 4 && ( m[nm] = vmModuleLoad( big, len, &r ) ) ) {

        nm++;
      }
      while ( nm && ni < kVmMaxInstances && ( i[ni] = vmInstNew( m[ni % nm], &kHost, &m_f, &r ) ) ) {

        ni++;
      }
      printf( "test_vm: modules first: %d typical maximal modules and %d instances, %u of %u B\n", nm, ni,
              (unsigned)vmHeapUsed(), (unsigned)kVmHeapMax );
      for ( int k = 0; k < ni; ++k ) {

        vmInstFree( i[k] );
      }
      // 3 modules and 7 instances, then the 4th module (its load needs the R7 instance and the loader's scratch)
      ni = 0;
      vmModuleFree( m[--nm] );
      while ( nm && ni < kVmMaxInstances && ( i[ni] = vmInstNew( m[ni % nm], &kHost, &m_f, &r ) ) ) {

        ni++;
      }
      m[nm]  = vmModuleLoad( big, len, &r );
      bool ok = NULL != m[nm];
      printf( "test_vm: 4th module last: %d modules and %d instances, then the 4th %s (%s)\n", nm, ni,
              ok ? "loaded" : "was refused", ok ? "ok" : r.msg );
      nm += ok;
      for ( int k = 0; k < ni; ++k ) {

        vmInstFree( i[k] );
      }
      for ( int k = 0; k < nm; ++k ) {

        vmModuleFree( m[k] );
      }
    }
    memFree( big );
    TEST_ASSERT_EQUAL_UINT32( base, vmHeapUsed() );
  }
}

// kVmHeapMax refuses what does not fit with VM_NO_MEMORY, whatever the count limits allow; what is loaded keeps
// running and freed memory is usable again. Dense modules, then typical ones, then instances: each step reaches the
// cap with 3 or 4 MiB alike, long before 5 modules or 7 instances.
static void test_heap_cap( void ) {

  size_t        len;
  uint32_t      code;
  uint8_t *     dense   = bigModule( kShapeDense, &len, &code );
  uint8_t *     typical = bigModule( kShapeTypical, &len, &code );
  vm_module_t * m[kVmMaxModules];
  vm_inst_t *   i[kVmMaxInstances];
  vm_result_t   r;
  memset( m, 0, sizeof m );
  memset( i, 0, sizeof i );
  TEST_ASSERT_EQUAL( ERR_OK, vmInit() );
  size_t base = vmHeapUsed();
  int    nm   = 0;
  int    ni   = 0;
  while ( nm < kVmMaxModules && ( m[nm] = vmModuleLoad( dense, len, &r ) ) ) {

    nm++;
  }
  int nd = nm;
  TEST_ASSERT_TRUE_MESSAGE( nd > 0 && nd < kVmMaxModules, "kVmHeapMax was never reached by dense modules" );
  TEST_ASSERT_EQUAL( VM_NO_MEMORY, r.status );
  TEST_ASSERT_NULL_MESSAGE( strstr( r.msg, "more than" ), r.msg );  // the cap, not a count
  TEST_ASSERT_TRUE( vmHeapUsed() <= kVmHeapMax );
  while ( nm < kVmMaxModules && ( m[nm] = vmModuleLoad( typical, len, &r ) ) ) {

    nm++;
  }
  TEST_ASSERT_TRUE_MESSAGE( nm < kVmMaxModules, "kVmHeapMax was never reached by typical modules" );
  TEST_ASSERT_EQUAL( VM_NO_MEMORY, r.status );
  while ( ni < kVmMaxInstances && ( i[ni] = vmInstNew( m[ni % nm], &kHost, &m_f, &r ) ) ) {

    ni++;
  }
  printf( "test_vm: the cap allowed %d dense and %d typical maximal modules and %d instances (%u of %u B)\n", nd,
          nm - nd, ni, (unsigned)vmHeapUsed(), (unsigned)kVmHeapMax );
  TEST_ASSERT_TRUE_MESSAGE( ni < kVmMaxInstances, "kVmHeapMax was never reached by instances" );
  TEST_ASSERT_EQUAL( VM_NO_MEMORY, r.status );
  TEST_ASSERT_NULL_MESSAGE( strstr( r.msg, "more than" ), r.msg );
  TEST_ASSERT_TRUE( vmHeapUsed() <= kVmHeapMax );
  // what is there keeps running, and freed memory is usable again
  for ( int k = 0; k < ni; ++k ) {

    TEST_ASSERT_EQUAL( VM_OK, vmCall( i[k], VM_FN_INIT, &r ) );
    vmInstFree( i[k] );
  }
  vmModuleFree( m[0] );
  m[0] = vmModuleLoad( dense, len, &r );
  TEST_ASSERT_NOT_NULL_MESSAGE( m[0], r.msg );
  for ( int k = 0; k < nm; ++k ) {

    vmModuleFree( m[k] );
  }
  TEST_ASSERT_EQUAL_UINT32( base, vmHeapUsed() );
  memFree( dense );
  memFree( typical );
}

// Every allocation of a load and an instantiation fails once in turn: the result is VM_NO_MEMORY and nothing leaks.
static void test_allocation_failures( void ) {

  size_t    len;
  char *    bytes = testReadFile( "sim/tests/vm/t_vm.wasm", &len );
  int       n     = 0;
  vm_result_t r;
  for ( ;; n++ ) {

    halHostFailAllocAfter( n );
    vm_module_t * m = vmModuleLoad( (const uint8_t *)bytes, len, &r );
    vm_inst_t *   i = m ? vmInstNew( m, &kHost, &m_f, &r ) : NULL;
    halHostFailAllocAfter( -1 );
    if ( i ) {

      TEST_ASSERT_EQUAL( VM_OK, poll( i, kModeResult, &r ) );
      vmInstFree( i );
      vmModuleFree( m );
      break;
    }
    TEST_ASSERT_EQUAL_MESSAGE( VM_NO_MEMORY, r.status, r.msg );
    vmModuleFree( m );
    vmShutdown();
    TEST_ASSERT_EQUAL_INT32_MESSAGE( m_live + 1, memLiveBlocks(), "leaked after a failed allocation" );
  }
  printf( "test_vm: %d allocations from vmInit to the first call, each one failed once\n", n );
  TEST_ASSERT_TRUE( n > 5 );
  memFree( bytes );
}

// Prints the interpreter speed for the record; sim/wasm/test-vm.sh checks it under Node (contract: >= 20 M/s).
static void test_speed( void ) {

  vm_module_t *   m;
  vm_inst_t *     i = vmInst( &m );
  vm_result_t     r;
  struct timespec t0;
  struct timespec t1;
  uint64_t        insns = 0;
  m_f.arg               = 300000;  // 1.8 M instructions, inside the 2 M budget of drv_poll
  clock_gettime( CLOCK_MONOTONIC, &t0 );
  for ( int k = 0; k < 20; ++k ) {

    TEST_ASSERT_EQUAL( VM_OK, poll( i, kModeCount, &r ) );
    insns += r.insns;
  }
  clock_gettime( CLOCK_MONOTONIC, &t1 );
  double s = (double)( t1.tv_sec - t0.tv_sec ) + ( t1.tv_nsec - t0.tv_nsec ) / 1e9;
  printf( "test_vm: speed %.0f M instructions/s (%llu in %.3f s)\n", (double)insns / s / 1e6,
          (unsigned long long)insns, s );
  // and how fast the budget stops for(;;)
  clock_gettime( CLOCK_MONOTONIC, &t0 );
  TEST_ASSERT_EQUAL( VM_BUDGET_INSNS, poll( i, kModeForever, &r ) );
  clock_gettime( CLOCK_MONOTONIC, &t1 );
  double ms = (double)( t1.tv_sec - t0.tv_sec ) * 1e3 + ( t1.tv_nsec - t0.tv_nsec ) / 1e6;
  printf( "test_vm: for(;;) stopped after %.1f ms\n", ms );
  vmInstFree( i );
  vmModuleFree( m );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_rejects_start_section );
  RUN_TEST( test_rejects_memory_not_two_pages );
  RUN_TEST( test_rejects_growable_memory );
  RUN_TEST( test_rejects_imported_memory );
  RUN_TEST( test_rejects_unknown_import );
  RUN_TEST( test_rejects_wrong_import_type );
  RUN_TEST( test_rejects_missing_export );
  RUN_TEST( test_rejects_wrong_abi );
  RUN_TEST( test_rejects_bulk_memory );
  RUN_TEST( test_rejects_post_instantiate );
  RUN_TEST( test_rejects_bad_header_and_size );
  RUN_TEST( test_accepts_sign_ext_and_sat_trunc );
  RUN_TEST( test_calls_and_results );
  RUN_TEST( test_missing_optional_export );
  RUN_TEST( test_loop_hits_instruction_budget );
  RUN_TEST( test_dead_after_budget );
  RUN_TEST( test_insns_reported );
  RUN_TEST( test_import_time_budget );
  RUN_TEST( test_bus_wait_not_charged );
  RUN_TEST( test_out_of_bounds_traps );
  RUN_TEST( test_unreachable_traps );
  RUN_TEST( test_stack_overflow_traps );
  RUN_TEST( test_bad_pointer_traps );
  RUN_TEST( test_host_trap_request );
  RUN_TEST( test_unterminated_text_traps );
  RUN_TEST( test_every_import_reaches_host );
  RUN_TEST( test_xfer_over_256_is_args );
  RUN_TEST( test_instances_isolated );
  RUN_TEST( test_heap_accounting );
  RUN_TEST( test_limits_5_modules_7_instances );
  RUN_TEST( test_psram_figures );
  RUN_TEST( test_heap_cap );
  RUN_TEST( test_allocation_failures );
  RUN_TEST( test_speed );
  return UNITY_END();
}
