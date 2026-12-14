// drvvm.c – The code-block VM on WAMR 2.4.6 (M23 contract §2.1, §2.4, §2.5): checks modules (R1–R7), runs instances
// with their own 128 kB linear memory, binds the 26 "cz" imports as raw natives and enforces the per-call budgets.
// Every byte comes from memAlloc(MEM_BIG), capped at kVmHeapMax. Built only with firmware/components/wamr.
#include "vm/drvvm.h"

#ifdef CAZNIC_HAVE_WAMR

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "base/log.h"
#include "base/mem.h"
#include "caznic_driver.h"
#include "wasm_export.h"

enum {
  kWasmStack  = 16 * 1024,  // interpreter frames of one instance (README.caznic.md: "wasm stack")
  kAbiInsns   = 10000,      // R7: cz_abi() at load
  kMaxImports = 64,         // function imports one module may declare (each one of the 26)
  kSigMax     = 24,         // a function type as text, "(iiiii)i"
  kAlign      = 8,          // WAMR expects 8-aligned linear memory
};

// ---------------------------------------------------------------- state

struct vm_module {
  wasm_module_t wm;
  uint8_t       has;    // bit per vm_fn_t the module exports
  uint8_t       insts;  // live instances
  bool          used;
};

struct vm_inst {
  wasm_module_inst_t   wi;
  wasm_exec_env_t      env;
  wasm_function_inst_t fns[VM_FN_COUNT];
  vm_module_t *        mod;
  const vm_host_t *    host;  // NULL for R7's probe: every import traps
  void *               ctx;
  uint64_t             hostUs;     // import time of the running call
  uint64_t             hostMaxUs;  // its budget
  uint32_t             hostMs;
  bool                 timeOver;  // the running call ran out of import time
  bool                 used;
  bool                 dead;
  char                 why[kVmMsgMax];  // what ended the instance
};

static vm_module_t m_modules[kVmMaxModules];
static vm_inst_t   m_insts[kVmMaxInstances];
static vm_inst_t   m_probe;  // R7's temporary instance, outside kVmMaxInstances
static bool        m_ready       = false;
static bool        m_failed      = false;  // vmInit failed
static size_t      m_heapUsed    = 0;
static bool        m_allocFailed = false;  // an allocation was refused since the flag was cleared
static char        m_moduleName[] = "cz";  // WAMR keeps the pointer

// ---------------------------------------------------------------- memory

// Each block starts with this head: the HAL block, so the payload can be 8-aligned whatever the HAL gives, and the
// sizes for realloc and the kVmHeapMax accounting.
typedef struct {
  void *   raw;
  uint32_t size;   // payload bytes
  uint32_t total;  // bytes taken from the HAL
} vm_head_t;

static void * blockAlloc( uint32_t t_size ) {

  size_t total = sizeof( vm_head_t ) + kAlign - 1 + (size_t)t_size;
  if ( total > (size_t)kVmHeapMax - m_heapUsed ) {

    m_allocFailed = true;
    return NULL;
  }
  uint8_t * raw = memAlloc( total, MEM_BIG );
  if ( !raw ) {

    m_allocFailed = true;
    return NULL;
  }
  uintptr_t   p = ( (uintptr_t)raw + sizeof( vm_head_t ) + kAlign - 1 ) & ~(uintptr_t)( kAlign - 1 );
  vm_head_t * h = (vm_head_t *)p - 1;
  h->raw        = raw;
  h->size       = t_size;
  h->total      = (uint32_t)total;
  m_heapUsed += total;
  return (void *)p;
}

static void blockFree( void * t_ptr ) {

  if ( t_ptr ) {

    vm_head_t * h = (vm_head_t *)t_ptr - 1;
    m_heapUsed -= h->total;
    memFree( h->raw );
  }
}

// WAMR's allocator (WASM_MEM_ALLOC_WITH_USAGE). Linear memories start zeroed, as wasm defines them.
static void * wamrMalloc( mem_alloc_usage_t t_usage, unsigned int t_size ) {

  void * p = blockAlloc( t_size );
  if ( p && Alloc_For_LinearMemory == t_usage ) {

    memset( p, 0, t_size );
  }
  return p;
}

static void * wamrRealloc( mem_alloc_usage_t t_usage, bool t_mapped, void * t_ptr, unsigned int t_size ) {

  (void)t_mapped;
  void * p = blockAlloc( t_size );
  if ( !p ) {

    return NULL;  // WAMR keeps the old block
  }
  uint32_t old = t_ptr ? ( (vm_head_t *)t_ptr - 1 )->size : 0;
  if ( t_ptr ) {

    memcpy( p, t_ptr, old < t_size ? old : t_size );
  }
  if ( Alloc_For_LinearMemory == t_usage && t_size > old ) {

    memset( (uint8_t *)p + old, 0, t_size - old );
  }
  blockFree( t_ptr );
  return p;
}

static void wamrFree( mem_alloc_usage_t t_usage, void * t_ptr ) {

  (void)t_usage;
  blockFree( t_ptr );
}

// ---------------------------------------------------------------- import helpers

static uint32_t argU32( const uint64_t * t_args, int t_k ) {

  uint32_t v;
  memcpy( &v, &t_args[t_k], sizeof v );  // WAMR stores an i32 in the first 4 bytes of its slot
  return v;
}

static float argF32( const uint64_t * t_args, int t_k ) {

  float v;
  memcpy( &v, &t_args[t_k], sizeof v );
  return v;
}

static void retI32( uint64_t * t_args, int32_t t_v ) { memcpy( &t_args[0], &t_v, sizeof t_v ); }

static void retF32( uint64_t * t_args, float t_v ) { memcpy( &t_args[0], &t_v, sizeof t_v ); }

static void trapf( wasm_exec_env_t t_env, const char * t_fmt, ... ) __attribute__( ( format( printf, 2, 3 ) ) );

// Ends the call with VM_TRAP: "cz_<import>: <why>". The attachment of every import is its C name.
static void trapf( wasm_exec_env_t t_env, const char * t_fmt, ... ) {

  char    why[kVmMsgMax];
  char    msg[kVmMsgMax];
  va_list ap;
  va_start( ap, t_fmt );
  vsnprintf( why, sizeof why, t_fmt, ap );
  va_end( ap );
  // A long reason is cut to fit; checking the length tells GCC the cut is expected.
  if ( snprintf( msg, sizeof msg, "%s: %s", (const char *)wasm_runtime_get_function_attachment( t_env ), why ) >=
       (int)sizeof msg ) {

    msg[sizeof msg - 1] = '\0';
  }
  wasm_runtime_set_exception( wasm_runtime_get_module_inst( t_env ), msg );
}

// The instance of the running call; NULL (after trapping) while R7 runs cz_abi without a host.
static vm_inst_t * live( wasm_exec_env_t t_env ) {

  vm_inst_t * i = wasm_runtime_get_user_data( t_env );
  if ( !i || !i->host ) {

    trapf( t_env, "not available while the module is checked" );
    return NULL;
  }
  return i;
}

// The native address of [t_app, t_app + t_len) in linear memory; false after trapping. Length 0 maps to NULL.
static bool mapBuf( wasm_exec_env_t t_env, uint32_t t_app, uint32_t t_len, uint8_t ** t_out ) {

  *t_out = NULL;
  if ( 0 == t_len ) {

    return true;
  }
  wasm_module_inst_t wi = wasm_runtime_get_module_inst( t_env );
  if ( !wasm_runtime_validate_app_addr( wi, t_app, t_len ) ) {

    trapf( t_env, "pointer out of range" );
    return false;
  }
  *t_out = wasm_runtime_addr_app_to_native( wi, t_app );
  return true;
}

typedef enum { STR_OK = 0, STR_RANGE, STR_UNTERMINATED } str_t;

// The string at t_app: *t_len bytes before the terminator, read at most kVmStrMax bytes far and never past memory.
static str_t mapStr( wasm_exec_env_t t_env, uint32_t t_app, const char ** t_out, uint32_t * t_len ) {

  wasm_module_inst_t wi = wasm_runtime_get_module_inst( t_env );
  uint64_t           start;
  uint64_t           end;
  if ( !wasm_runtime_get_app_addr_range( wi, t_app, &start, &end ) ) {

    return STR_RANGE;
  }
  uint32_t     max = end - t_app < kVmStrMax ? (uint32_t)( end - t_app ) : (uint32_t)kVmStrMax;
  const char * s   = wasm_runtime_addr_app_to_native( wi, t_app );
  const char * z   = memchr( s, 0, max );
  *t_out           = s;
  *t_len           = z ? (uint32_t)( z - s ) : max;
  return z ? STR_OK : STR_UNTERMINATED;
}

static uint64_t hostNow( const vm_inst_t * t_i ) { return t_i->host->nowUs( t_i->ctx ); }

// Charges the time since t_start, bus-lock waits excluded, to the running call. False (and the call ends with
// VM_BUDGET_TIME) once the call's import time is over budget.
static bool charge( wasm_exec_env_t t_env, vm_inst_t * t_i, uint64_t t_start, uint32_t t_waitUs ) {

  uint64_t now   = hostNow( t_i );
  uint64_t spent = now > t_start ? now - t_start : 0;
  t_i->hostUs += spent > t_waitUs ? spent - t_waitUs : 0;
  if ( t_i->hostUs <= t_i->hostMaxUs ) {

    return true;
  }
  char msg[kVmMsgMax];
  snprintf( msg, sizeof msg, "import time over %u ms", (unsigned)t_i->hostMs );
  t_i->timeOver = true;
  wasm_runtime_set_exception( wasm_runtime_get_module_inst( t_env ), msg );
  return false;
}

// ---------------------------------------------------------------- imports: bus

// Runs a bus request whose buffers are mapped; its result goes back as an i32.
static void busRun( wasm_exec_env_t t_env, uint64_t * t_args, vm_io_t * t_io ) {

  vm_inst_t * i = live( t_env );
  if ( !i ) {

    return;
  }
  uint64_t start = hostNow( i );
  int32_t  rc    = i->host->io( i->ctx, t_io );
  bool     ok    = charge( t_env, i, start, t_io->waitUs );
  if ( VM_HOST_TRAP == rc ) {

    i->timeOver = false;
    trapf( t_env, "stopped by the host" );
    return;
  }
  if ( ok ) {

    retI32( t_args, rc );
  }
}

// Length check, then pointers: the write buffer at t_w (wn bytes) and the read buffer at t_r (rn bytes). False when
// the call is answered already (CZ_ERR_ARGS) or trapped.
static bool busMap( wasm_exec_env_t t_env, uint64_t * t_args, vm_io_t * t_io, uint32_t t_w, uint32_t t_r ) {

  if ( t_io->wn > CZ_XFER_MAX || t_io->rn > CZ_XFER_MAX ) {

    retI32( t_args, CZ_ERR_ARGS );
    return false;
  }
  uint8_t * w;
  uint8_t * r;
  if ( !mapBuf( t_env, t_w, t_io->wn, &w ) || !mapBuf( t_env, t_r, t_io->rn, &r ) ) {

    return false;
  }
  t_io->w = w;
  t_io->r = r;
  return true;
}

static void imI2cWrite( wasm_exec_env_t t_env, uint64_t * t_args ) {

  vm_io_t io = { .kind = VM_IO_I2C_WRITE, .wn = argU32( t_args, 1 ) };
  if ( busMap( t_env, t_args, &io, argU32( t_args, 0 ), 0 ) ) {

    busRun( t_env, t_args, &io );
  }
}

static void imI2cRead( wasm_exec_env_t t_env, uint64_t * t_args ) {

  vm_io_t io = { .kind = VM_IO_I2C_READ, .rn = argU32( t_args, 1 ) };
  if ( busMap( t_env, t_args, &io, 0, argU32( t_args, 0 ) ) ) {

    busRun( t_env, t_args, &io );
  }
}

static void imI2cWriteRead( wasm_exec_env_t t_env, uint64_t * t_args ) {

  vm_io_t io = { .kind = VM_IO_I2C_WRITE_READ, .wn = argU32( t_args, 1 ), .rn = argU32( t_args, 3 ) };
  if ( busMap( t_env, t_args, &io, argU32( t_args, 0 ), argU32( t_args, 2 ) ) ) {

    busRun( t_env, t_args, &io );
  }
}

static void imI2cAux( wasm_exec_env_t t_env, uint64_t * t_args ) {

  uint32_t addr = argU32( t_args, 0 );
  vm_io_t  io   = { .kind = VM_IO_I2C_AUX, .addr = (uint8_t)addr };
  io.wn         = argU32( t_args, 2 );
  io.rn         = argU32( t_args, 4 );
  if ( addr > 0xFF ) {

    retI32( t_args, CZ_ERR_ARGS );  // not an address at all; the host judges the rest
    return;
  }
  if ( busMap( t_env, t_args, &io, argU32( t_args, 1 ), argU32( t_args, 3 ) ) ) {

    busRun( t_env, t_args, &io );
  }
}

static void imSpiTransfer( wasm_exec_env_t t_env, uint64_t * t_args ) {

  uint32_t tx = argU32( t_args, 0 );
  uint32_t rx = argU32( t_args, 1 );
  uint32_t n  = argU32( t_args, 2 );
  vm_io_t  io = { .kind = VM_IO_SPI, .flags = argU32( t_args, 3 ), .wn = n, .rn = n };
  if ( n > CZ_XFER_MAX ) {

    retI32( t_args, CZ_ERR_ARGS );
    return;
  }
  uint8_t * w;
  uint8_t * r;
  // Pointer 0 is NULL here: zeros go out, or the received bytes are dropped.
  if ( !mapBuf( t_env, tx, tx ? n : 0, &w ) || !mapBuf( t_env, rx, rx ? n : 0, &r ) ) {

    return;
  }
  io.w = w;
  io.r = r;
  busRun( t_env, t_args, &io );
}

static void imUartWrite( wasm_exec_env_t t_env, uint64_t * t_args ) {

  vm_io_t io = { .kind = VM_IO_UART_WRITE, .wn = argU32( t_args, 1 ) };
  if ( busMap( t_env, t_args, &io, argU32( t_args, 0 ), 0 ) ) {

    busRun( t_env, t_args, &io );
  }
}

static void imUartRead( wasm_exec_env_t t_env, uint64_t * t_args ) {

  vm_io_t io = { .kind = VM_IO_UART_READ, .rn = argU32( t_args, 1 ), .timeoutMs = argU32( t_args, 2 ) };
  if ( busMap( t_env, t_args, &io, 0, argU32( t_args, 0 ) ) ) {

    busRun( t_env, t_args, &io );
  }
}

static void imUartAvailable( wasm_exec_env_t t_env, uint64_t * t_args ) {

  vm_io_t io = { .kind = VM_IO_UART_AVAILABLE };
  busRun( t_env, t_args, &io );
}

// ---------------------------------------------------------------- imports: ports and parameters

static bool readIn( wasm_exec_env_t t_env, const uint64_t * t_args, vm_in_t * t_v ) {

  vm_inst_t * i = live( t_env );
  if ( !i ) {

    return false;
  }
  uint32_t port = argU32( t_args, 0 );
  memset( t_v, 0, sizeof *t_v );
  uint64_t start = hostNow( i );
  int32_t  rc    = i->host->in( i->ctx, port, t_v );
  bool     ok    = charge( t_env, i, start, 0 );
  if ( VM_HOST_TRAP == rc ) {

    i->timeOver = false;
    trapf( t_env, "no input %d", (int)port );
    return false;
  }
  return ok;
}

static void imIn( wasm_exec_env_t t_env, uint64_t * t_args ) {

  vm_in_t v;
  if ( readIn( t_env, t_args, &v ) ) {

    retF32( t_args, v.num );
  }
}

static void imInBool( wasm_exec_env_t t_env, uint64_t * t_args ) {

  vm_in_t v;
  if ( readIn( t_env, t_args, &v ) ) {

    retI32( t_args, 0 != v.bits );  // a C bool must be 0 or 1
  }
}

static void imInColor( wasm_exec_env_t t_env, uint64_t * t_args ) {

  vm_in_t v;
  if ( readIn( t_env, t_args, &v ) ) {

    retI32( t_args, (int32_t)v.bits );
  }
}

static void imInValid( wasm_exec_env_t t_env, uint64_t * t_args ) {

  vm_in_t v;
  if ( readIn( t_env, t_args, &v ) ) {

    retI32( t_args, v.valid );
  }
}

static void writeOut( wasm_exec_env_t t_env, const uint64_t * t_args, const vm_out_t * t_v ) {

  vm_inst_t * i = live( t_env );
  if ( !i ) {

    return;
  }
  uint32_t port  = argU32( t_args, 0 );
  uint64_t start = hostNow( i );
  int32_t  rc    = i->host->out( i->ctx, port, t_v );
  charge( t_env, i, start, 0 );
  if ( VM_HOST_TRAP == rc ) {

    i->timeOver = false;
    trapf( t_env, "no output %d of this type", (int)port );
  }
}

static void imOut( wasm_exec_env_t t_env, uint64_t * t_args ) {

  vm_out_t v = { .kind = VM_OUT_NUM, .num = argF32( t_args, 1 ) };
  writeOut( t_env, t_args, &v );
}

static void imOutBool( wasm_exec_env_t t_env, uint64_t * t_args ) {

  vm_out_t v = { .kind = VM_OUT_BOOL, .bits = 0 != argU32( t_args, 1 ) };
  writeOut( t_env, t_args, &v );
}

static void imOutColor( wasm_exec_env_t t_env, uint64_t * t_args ) {

  vm_out_t v = { .kind = VM_OUT_COLOR, .bits = argU32( t_args, 1 ) & 0xFFFFFFu };
  writeOut( t_env, t_args, &v );
}

static void imOutText( wasm_exec_env_t t_env, uint64_t * t_args ) {

  vm_out_t v = { .kind = VM_OUT_TEXT };
  uint32_t n;
  switch ( mapStr( t_env, argU32( t_args, 1 ), &v.text, &n ) ) {

  case STR_RANGE:        trapf( t_env, "pointer out of range" ); return;
  case STR_UNTERMINATED: trapf( t_env, "text not terminated within %d bytes", kVmStrMax ); return;
  default:               writeOut( t_env, t_args, &v ); return;
  }
}

static void imOutInvalid( wasm_exec_env_t t_env, uint64_t * t_args ) {

  vm_out_t v = { .kind = VM_OUT_INVALID };
  writeOut( t_env, t_args, &v );
}

// The host's parameter callback, timed; false after trapping.
static bool readParam( wasm_exec_env_t t_env, uint32_t t_index, float * t_num, char * t_text, uint32_t t_cap,
                       int32_t * t_rc ) {

  vm_inst_t * i = live( t_env );
  if ( !i ) {

    return false;
  }
  uint64_t start = hostNow( i );
  *t_rc          = i->host->param( i->ctx, t_index, t_num, t_text, t_cap );
  bool ok        = charge( t_env, i, start, 0 );
  if ( VM_HOST_TRAP == *t_rc ) {

    i->timeOver = false;
    trapf( t_env, "no parameter %d of this type", (int)t_index );
    return false;
  }
  return ok;
}

static void imParam( wasm_exec_env_t t_env, uint64_t * t_args ) {

  float   num = 0;
  int32_t rc;
  if ( readParam( t_env, argU32( t_args, 0 ), &num, NULL, 0, &rc ) ) {

    retF32( t_args, num );
  }
}

static void imParamText( wasm_exec_env_t t_env, uint64_t * t_args ) {

  uint32_t  cap = argU32( t_args, 2 );
  uint8_t * buf;
  char      none[1];  // a zero-sized buffer still learns the length
  int32_t   rc;
  if ( mapBuf( t_env, argU32( t_args, 1 ), cap, &buf )
       && readParam( t_env, argU32( t_args, 0 ), NULL, buf ? (char *)buf : none, buf ? cap : 1, &rc ) ) {

    retI32( t_args, rc );
  }
}

// ---------------------------------------------------------------- imports: time and the rest

static void imMicros( wasm_exec_env_t t_env, uint64_t * t_args ) {

  vm_inst_t * i = live( t_env );
  if ( i ) {

    uint64_t now = hostNow( i );
    memcpy( &t_args[0], &now, sizeof now );
  }
}

static void imMillis( wasm_exec_env_t t_env, uint64_t * t_args ) {

  vm_inst_t * i = live( t_env );
  if ( i ) {

    retI32( t_args, (int32_t)(uint32_t)( hostNow( i ) / 1000u ) );
  }
}

static void imDelayUs( wasm_exec_env_t t_env, uint64_t * t_args ) {

  vm_inst_t * i = live( t_env );
  if ( i ) {

    uint64_t start = hostNow( i );
    i->host->delayUs( i->ctx, argU32( t_args, 0 ) );
    charge( t_env, i, start, 0 );
  }
}

static void imArmed( wasm_exec_env_t t_env, uint64_t * t_args ) {

  vm_inst_t * i = live( t_env );
  if ( i ) {

    uint64_t start = hostNow( i );
    bool     armed = i->host->armed( i->ctx );
    if ( charge( t_env, i, start, 0 ) ) {

      retI32( t_args, armed );
    }
  }
}

static void imLog( wasm_exec_env_t t_env, uint64_t * t_args ) {

  const char * s;
  uint32_t     n;
  char         line[kVmStrMax + 1];
  if ( STR_RANGE == mapStr( t_env, argU32( t_args, 0 ), &s, &n ) ) {

    trapf( t_env, "pointer out of range" );
    return;
  }
  vm_inst_t * i = live( t_env );
  if ( i ) {

    memcpy( line, s, n );  // a line without terminator is cut, not refused
    line[n]        = 0;
    uint64_t start = hostNow( i );
    i->host->log( i->ctx, line );
    charge( t_env, i, start, 0 );
  }
}

// The key and the value buffer of a store import; false when the call is answered already or trapped.
static bool storeMap( wasm_exec_env_t t_env, uint64_t * t_args, const char ** t_key, uint8_t ** t_buf ) {

  uint32_t n;
  switch ( mapStr( t_env, argU32( t_args, 0 ), t_key, &n ) ) {

  case STR_RANGE:        trapf( t_env, "pointer out of range" ); return false;
  case STR_UNTERMINATED: retI32( t_args, CZ_ERR_ARGS ); return false;
  default:               return mapBuf( t_env, argU32( t_args, 1 ), argU32( t_args, 2 ), t_buf );
  }
}

static void imStoreGet( wasm_exec_env_t t_env, uint64_t * t_args ) {

  const char * key;
  uint8_t *    buf;
  vm_inst_t *  i;
  if ( storeMap( t_env, t_args, &key, &buf ) && ( i = live( t_env ) ) ) {

    uint64_t start = hostNow( i );
    int32_t  rc    = i->host->storeGet( i->ctx, key, buf, argU32( t_args, 2 ) );
    if ( charge( t_env, i, start, 0 ) ) {

      retI32( t_args, rc );
    }
  }
}

static void imStoreSet( wasm_exec_env_t t_env, uint64_t * t_args ) {

  const char * key;
  uint8_t *    buf;
  vm_inst_t *  i;
  if ( storeMap( t_env, t_args, &key, &buf ) && ( i = live( t_env ) ) ) {

    uint64_t start = hostNow( i );
    int32_t  rc    = i->host->storeSet( i->ctx, key, buf, argU32( t_args, 2 ) );
    if ( charge( t_env, i, start, 0 ) ) {

      retI32( t_args, rc );
    }
  }
}

// The import table of contract §2.4. WAMR sorts it in place at registration. Signatures use only i, I and f: the VM
// checks pointers itself. The attachment is the import's C name, for trap messages.
#define CZ_NATIVE( t_name, t_fn, t_sig ) { #t_name, (void *)t_fn, t_sig, (void *)"cz_" #t_name }
static NativeSymbol m_natives[] = {
  CZ_NATIVE( i2c_write, imI2cWrite, "(ii)i" ),
  CZ_NATIVE( i2c_read, imI2cRead, "(ii)i" ),
  CZ_NATIVE( i2c_write_read, imI2cWriteRead, "(iiii)i" ),
  CZ_NATIVE( i2c_aux, imI2cAux, "(iiiii)i" ),
  CZ_NATIVE( spi_transfer, imSpiTransfer, "(iiii)i" ),
  CZ_NATIVE( uart_write, imUartWrite, "(ii)i" ),
  CZ_NATIVE( uart_read, imUartRead, "(iii)i" ),
  CZ_NATIVE( uart_available, imUartAvailable, "()i" ),
  CZ_NATIVE( in, imIn, "(i)f" ),
  CZ_NATIVE( in_bool, imInBool, "(i)i" ),
  CZ_NATIVE( in_color, imInColor, "(i)i" ),
  CZ_NATIVE( in_valid, imInValid, "(i)i" ),
  CZ_NATIVE( out, imOut, "(if)" ),
  CZ_NATIVE( out_bool, imOutBool, "(ii)" ),
  CZ_NATIVE( out_color, imOutColor, "(ii)" ),
  CZ_NATIVE( out_text, imOutText, "(ii)" ),
  CZ_NATIVE( out_invalid, imOutInvalid, "(i)" ),
  CZ_NATIVE( param, imParam, "(i)f" ),
  CZ_NATIVE( param_text, imParamText, "(iii)i" ),
  CZ_NATIVE( micros, imMicros, "()I" ),
  CZ_NATIVE( millis, imMillis, "()i" ),
  CZ_NATIVE( delay_us, imDelayUs, "(i)" ),
  CZ_NATIVE( armed, imArmed, "()i" ),
  CZ_NATIVE( log, imLog, "(i)" ),
  CZ_NATIVE( store_get, imStoreGet, "(iii)i" ),
  CZ_NATIVE( store_set, imStoreSet, "(iii)i" ),
};
#undef CZ_NATIVE

enum { kImportCount = sizeof m_natives / sizeof m_natives[0] };

static const char * importType( const char * t_name, size_t t_len ) {

  for ( size_t k = 0; k < kImportCount; ++k ) {

    if ( strlen( m_natives[k].symbol ) == t_len && 0 == memcmp( m_natives[k].symbol, t_name, t_len ) ) {

      return m_natives[k].signature;
    }
  }
  return NULL;
}

// ---------------------------------------------------------------- module rules R1–R6 (section level)

// What the scan of a module found. Opcode-level rules (R6) are left to WAMR's validating loader, which is built
// without bulk memory, reference types and SIMD and refuses their opcodes.
typedef struct {
  const uint8_t * types;  // type section body, after its count
  const uint8_t * typesEnd;
  uint32_t        typeCount;
  const uint8_t * funcs;  // function section body, after its count
  const uint8_t * funcsEnd;
  uint32_t        funcCount;
  uint32_t        importFuncs;
  uint32_t        importTypes[kMaxImports];  // type index of each function import
  bool            memory;
  uint8_t         has;  // vm_fn_t bits of the exports
  bool            abi;
  char *          msg;  // kVmMsgMax bytes
} scan_t;

static const struct {
  const char * name;
  const char * sig;
  int          fn;  // vm_fn_t, or -1 for cz_abi
} kExports[] = {
  { "cz_abi", "()i", -1 },          { "drv_detect", "()i", VM_FN_DETECT }, { "drv_init", "()i", VM_FN_INIT },
  { "drv_poll", "()i", VM_FN_POLL }, { "drv_write", "()i", VM_FN_WRITE },  { "drv_stop", "()", VM_FN_STOP },
  { "drv_safe", "()i", VM_FN_SAFE },
};

static bool refuse( scan_t * t_s, const char * t_fmt, ... ) __attribute__( ( format( printf, 2, 3 ) ) );

static bool refuse( scan_t * t_s, const char * t_fmt, ... ) {

  va_list ap;
  va_start( ap, t_fmt );
  vsnprintf( t_s->msg, kVmMsgMax, t_fmt, ap );
  va_end( ap );
  return false;
}

static bool leb( const uint8_t ** t_p, const uint8_t * t_end, uint32_t * t_v ) {

  uint32_t v = 0;
  for ( int shift = 0; shift < 35; shift += 7 ) {

    if ( *t_p >= t_end ) {

      return false;
    }
    uint8_t b = *( *t_p )++;
    if ( 28 == shift && ( b & 0xF0 ) ) {

      return false;  // more than 32 bits
    }
    v |= (uint32_t)( b & 0x7F ) << shift;
    if ( !( b & 0x80 ) ) {

      *t_v = v;
      return true;
    }
  }
  return false;
}

// A length-prefixed name; false when it does not fit.
static bool name( const uint8_t ** t_p, const uint8_t * t_end, const char ** t_s, uint32_t * t_len ) {

  if ( !leb( t_p, t_end, t_len ) || *t_len > (size_t)( t_end - *t_p ) ) {

    return false;
  }
  *t_s = (const char *)*t_p;
  *t_p += *t_len;
  return true;
}

static char valueChar( uint8_t t_type ) {

  switch ( t_type ) {

  case 0x7F: return 'i';
  case 0x7E: return 'I';
  case 0x7D: return 'f';
  case 0x7C: return 'F';
  default:   return '?';  // v128 and references: matches no import or export
  }
}

// Appends a vector of value types to t_sig; false when malformed.
static bool valueTypes( const uint8_t ** t_p, const uint8_t * t_end, char * t_sig, size_t * t_n ) {

  uint32_t count;
  if ( !leb( t_p, t_end, &count ) || count > (size_t)( t_end - *t_p ) ) {

    return false;
  }
  for ( uint32_t k = 0; k < count; ++k ) {

    char c = valueChar( *( *t_p )++ );
    if ( *t_n + 2 < kSigMax ) {

      t_sig[( *t_n )++] = c;
    }
    else {

      t_sig[1] = '?';  // too long for any of ours
    }
  }
  return true;
}

// The function type number t_index as "(params)results"; false when malformed or missing.
static bool typeSig( const scan_t * t_s, uint32_t t_index, char * t_sig ) {

  const uint8_t * p = t_s->types;
  if ( !p || t_index >= t_s->typeCount ) {

    return false;
  }
  for ( uint32_t k = 0; k <= t_index; ++k ) {

    size_t n = 0;
    if ( p >= t_s->typesEnd || 0x60 != *p++ ) {

      return false;
    }
    t_sig[n++] = '(';
    if ( !valueTypes( &p, t_s->typesEnd, t_sig, &n ) ) {

      return false;
    }
    t_sig[n++] = ')';
    if ( !valueTypes( &p, t_s->typesEnd, t_sig, &n ) ) {

      return false;
    }
    t_sig[n] = 0;
  }
  return true;
}

// The type of function t_func (imports first, then the function section).
static bool funcSig( const scan_t * t_s, uint32_t t_func, char * t_sig ) {

  if ( t_func < t_s->importFuncs ) {

    return typeSig( t_s, t_s->importTypes[t_func], t_sig );
  }
  const uint8_t * p    = t_s->funcs;
  uint32_t        type = 0;
  t_func -= t_s->importFuncs;
  if ( !p || t_func >= t_s->funcCount ) {

    return false;
  }
  for ( uint32_t k = 0; k <= t_func; ++k ) {

    if ( !leb( &p, t_s->funcsEnd, &type ) ) {

      return false;
    }
  }
  return typeSig( t_s, type, t_sig );
}

static bool scanImports( scan_t * t_s, const uint8_t * t_p, const uint8_t * t_end ) {

  uint32_t count;
  if ( !leb( &t_p, t_end, &count ) ) {

    return refuse( t_s, "malformed import section" );
  }
  for ( uint32_t k = 0; k < count; ++k ) {

    const char * mod;
    const char * field;
    uint32_t     modLen;
    uint32_t     fieldLen;
    uint32_t     type;
    char         sig[kSigMax];
    if ( !name( &t_p, t_end, &mod, &modLen ) || !name( &t_p, t_end, &field, &fieldLen ) || t_p >= t_end ) {

      return refuse( t_s, "malformed import section" );
    }
    const char * want = 2 == modLen && 0 == memcmp( mod, "cz", 2 ) ? importType( field, fieldLen ) : NULL;
    if ( 0 != *t_p++ ) {

      return refuse( t_s, "import %.*s.%.*s: only functions can be imported", (int)( modLen > 16 ? 16 : modLen ), mod,
                     (int)( fieldLen > 24 ? 24 : fieldLen ), field );
    }
    if ( !want ) {

      return refuse( t_s, "unknown import %.*s.%.*s", (int)( modLen > 16 ? 16 : modLen ), mod,
                     (int)( fieldLen > 24 ? 24 : fieldLen ), field );
    }
    if ( !leb( &t_p, t_end, &type ) || t_s->importFuncs >= kMaxImports ) {

      return refuse( t_s, "malformed import section" );
    }
    if ( !typeSig( t_s, type, sig ) || 0 != strcmp( sig, want ) ) {

      return refuse( t_s, "import cz.%.*s: wrong type", (int)fieldLen, field );
    }
    t_s->importTypes[t_s->importFuncs++] = type;
  }
  return true;
}

static bool scanMemory( scan_t * t_s, const uint8_t * t_p, const uint8_t * t_end ) {

  uint32_t count;
  uint32_t flags;
  uint32_t min;
  uint32_t max = 0;
  if ( !leb( &t_p, t_end, &count ) || !leb( &t_p, t_end, &flags ) || !leb( &t_p, t_end, &min )
       || ( ( flags & 1 ) && !leb( &t_p, t_end, &max ) ) ) {

    return refuse( t_s, "malformed memory section" );
  }
  if ( 1 != count ) {

    return refuse( t_s, "exactly one memory is allowed" );
  }
  if ( 1 != flags || kVmMemPages != min || kVmMemPages != max ) {

    return refuse( t_s, "memory must be exactly %d pages (min = max), not shared", kVmMemPages );
  }
  t_s->memory = true;
  return true;
}

static bool scanExports( scan_t * t_s, const uint8_t * t_p, const uint8_t * t_end ) {

  uint32_t count;
  if ( !leb( &t_p, t_end, &count ) ) {

    return refuse( t_s, "malformed export section" );
  }
  for ( uint32_t k = 0; k < count; ++k ) {

    const char * s;
    uint32_t     len;
    uint32_t     index;
    if ( !name( &t_p, t_end, &s, &len ) || t_p >= t_end ) {

      return refuse( t_s, "malformed export section" );
    }
    uint8_t kind = *t_p++;
    if ( !leb( &t_p, t_end, &index ) ) {

      return refuse( t_s, "malformed export section" );
    }
    // WAMR runs an export of this name at instantiation, outside every budget (like a start function, R2).
    if ( 18 == len && 0 == memcmp( s, "__post_instantiate", 18 ) ) {

      return refuse( t_s, "export __post_instantiate not allowed" );
    }
    for ( size_t e = 0; e < sizeof kExports / sizeof kExports[0]; ++e ) {

      char sig[kSigMax];
      if ( strlen( kExports[e].name ) != len || 0 != memcmp( kExports[e].name, s, len ) ) {

        continue;
      }
      if ( 0 != kind || !funcSig( t_s, index, sig ) || 0 != strcmp( sig, kExports[e].sig ) ) {

        return refuse( t_s, "export %s: wrong type", kExports[e].name );
      }
      if ( kExports[e].fn < 0 ) {

        t_s->abi = true;
      }
      else {

        t_s->has |= (uint8_t)( 1u << kExports[e].fn );
      }
    }
  }
  return true;
}

// The vector count of a section that is kept for later lookups.
static bool keep( scan_t * t_s, const uint8_t * t_p, const uint8_t * t_end, const uint8_t ** t_body,
                  const uint8_t ** t_bodyEnd, uint32_t * t_count ) {

  if ( !leb( &t_p, t_end, t_count ) ) {

    return refuse( t_s, "malformed section" );
  }
  *t_body    = t_p;
  *t_bodyEnd = t_end;
  return true;
}

static bool scanSection( scan_t * t_s, uint8_t t_id, const uint8_t * t_p, const uint8_t * t_end ) {

  switch ( t_id ) {

  case 1:  return keep( t_s, t_p, t_end, &t_s->types, &t_s->typesEnd, &t_s->typeCount );
  case 2:  return scanImports( t_s, t_p, t_end );
  case 3:  return keep( t_s, t_p, t_end, &t_s->funcs, &t_s->funcsEnd, &t_s->funcCount );
  case 5:  return scanMemory( t_s, t_p, t_end );
  case 7:  return scanExports( t_s, t_p, t_end );
  case 8:  return refuse( t_s, "start function not allowed" );  // it would run unmetered at instantiation
  case 12: return refuse( t_s, "data count section not allowed" );
  default: return true;  // custom, table, global, element, code, data: WAMR validates them
  }
}

// R1–R5 and the section-level part of R2; fills *t_s.
static bool scanModule( scan_t * t_s, const uint8_t * t_bytes, size_t t_len ) {

  static const uint8_t kHead[8] = { 0, 'a', 's', 'm', 1, 0, 0, 0 };
  if ( !t_bytes || t_len < sizeof kHead || 0 != memcmp( t_bytes, kHead, sizeof kHead ) ) {

    return refuse( t_s, "not a wasm module (version 1)" );
  }
  if ( t_len > kVmWasmMax ) {

    return refuse( t_s, "module is %u bytes, more than %d", (unsigned)t_len, kVmWasmMax );
  }
  const uint8_t * p    = t_bytes + sizeof kHead;
  const uint8_t * end  = t_bytes + t_len;
  uint8_t         last = 0;
  while ( p < end ) {

    uint8_t  id = *p++;
    uint32_t size;
    if ( !leb( &p, end, &size ) || size > (size_t)( end - p ) ) {

      return refuse( t_s, "malformed section %u", id );
    }
    if ( id > 12 || ( id && id <= last ) ) {

      return refuse( t_s, "unexpected section %u", id );  // ordered, known sections only (WAMR checks the rest)
    }
    last = id ? id : last;
    if ( !scanSection( t_s, id, p, p + size ) ) {

      return false;
    }
    p += size;
  }
  if ( !t_s->memory ) {

    return refuse( t_s, "the module must define its memory (%d pages)", kVmMemPages );
  }
  static const int kRequired[] = { -1, VM_FN_INIT, VM_FN_POLL };
  for ( size_t k = 0; k < sizeof kRequired / sizeof kRequired[0]; ++k ) {

    if ( kRequired[k] < 0 ? !t_s->abi : !( t_s->has & ( 1u << kRequired[k] ) ) ) {

      return refuse( t_s, "missing export %s", kRequired[k] < 0 ? "cz_abi" : vmFnName( (vm_fn_t)kRequired[k] ) );
    }
  }
  return true;
}

// ---------------------------------------------------------------- results

static void resultSet( vm_result_t * t_res, vm_status_t t_s, const char * t_fmt, ... )
  __attribute__( ( format( printf, 3, 4 ) ) );

static void resultSet( vm_result_t * t_res, vm_status_t t_s, const char * t_fmt, ... ) {

  va_list ap;
  t_res->status = t_s;
  va_start( ap, t_fmt );
  vsnprintf( t_res->msg, sizeof t_res->msg, t_fmt, ap );
  va_end( ap );
}

// WAMR's messages without its prefixes ("WASM module load failed: …", "Exception: …").
static const char * plain( const char * t_msg ) {

  static const char * const kPrefixes[] = { "WASM module load failed: ", "WASM module instantiate failed: ",
                                            "Exception: " };
  for ( size_t k = 0; t_msg && k < sizeof kPrefixes / sizeof kPrefixes[0]; ++k ) {

    size_t n = strlen( kPrefixes[k] );
    if ( 0 == strncmp( t_msg, kPrefixes[k], n ) ) {

      return t_msg + n;
    }
  }
  return t_msg ? t_msg : "";
}

// ---------------------------------------------------------------- runtime

bool vmAvailable( void ) { return !m_failed; }

size_t vmHeapUsed( void ) { return m_heapUsed; }

err_t vmInit( void ) {

  if ( m_ready ) {

    return ERR_OK;
  }
  RuntimeInitArgs args;
  memset( &args, 0, sizeof args );
  args.mem_alloc_type                          = Alloc_With_Allocator;
  args.mem_alloc_option.allocator.malloc_func  = (void *)wamrMalloc;
  args.mem_alloc_option.allocator.realloc_func = (void *)wamrRealloc;
  args.mem_alloc_option.allocator.free_func    = (void *)wamrFree;
  if ( !wasm_runtime_full_init( &args ) ) {

    m_failed = true;
    logWrite( HAL_LOG_ERROR, "code VM: WAMR did not start" );
    return ERR_NO_MEMORY;
  }
  wasm_runtime_set_log_level( WASM_LOG_LEVEL_ERROR );
  if ( !wasm_runtime_register_natives_raw( "cz", m_natives, kImportCount ) ) {

    wasm_runtime_destroy();
    m_failed = true;
    logWrite( HAL_LOG_ERROR, "code VM: no memory for the imports" );
    return ERR_NO_MEMORY;
  }
  m_ready  = true;
  m_failed = false;
  return ERR_OK;
}

static void instRelease( vm_inst_t * t_i ) {

  if ( t_i->env ) {

    wasm_runtime_destroy_exec_env( t_i->env );
  }
  if ( t_i->wi ) {

    wasm_runtime_deinstantiate( t_i->wi );
  }
  if ( t_i->mod && t_i->mod->insts ) {

    t_i->mod->insts--;
  }
  memset( t_i, 0, sizeof *t_i );
}

void vmShutdown( void ) {

  if ( !m_ready ) {

    return;
  }
  for ( size_t k = 0; k < kVmMaxInstances; ++k ) {

    vmInstFree( &m_insts[k] );
  }
  for ( size_t k = 0; k < kVmMaxModules; ++k ) {

    vmModuleFree( &m_modules[k] );
  }
  wasm_runtime_unregister_natives( "cz", m_natives );
  wasm_runtime_destroy();
  m_ready = false;
}

// A new instance of t_m in t_i (a free slot or the probe): instantiation, exec env, exported functions.
static bool instMake( vm_inst_t * t_i, vm_module_t * t_m, vm_result_t * t_res ) {

  char              err[128];
  InstantiationArgs args;
  memset( &args, 0, sizeof args );
  args.default_stack_size     = kWasmStack;
  args.host_managed_heap_size = 0;  // no app heap: cz_alloc takes its arena from linear memory
  args.max_memory_pages       = kVmMemPages;
  memset( t_i, 0, sizeof *t_i );
  m_allocFailed = false;
  t_i->wi       = wasm_runtime_instantiate_ex( t_m->wm, &args, err, sizeof err );
  if ( !t_i->wi ) {

    resultSet( t_res, m_allocFailed ? VM_NO_MEMORY : VM_INVALID, "%s", plain( err ) );
    return false;
  }
  t_i->mod = t_m;
  t_m->insts++;
  t_i->env = wasm_runtime_create_exec_env( t_i->wi, kWasmStack );
  if ( !t_i->env ) {

    instRelease( t_i );
    resultSet( t_res, VM_NO_MEMORY, "no memory for the wasm stack" );
    return false;
  }
  wasm_runtime_set_user_data( t_i->env, t_i );
  for ( int f = 0; f < VM_FN_COUNT; ++f ) {

    t_i->fns[f] = t_m->has & ( 1u << f ) ? wasm_runtime_lookup_function( t_i->wi, vmFnName( (vm_fn_t)f ) ) : NULL;
  }
  t_i->used = true;
  return true;
}

// One metered call of t_f: its own instruction limit and import-time budget.
static vm_status_t run( vm_inst_t * t_i, wasm_function_inst_t t_f, uint32_t t_insns, uint32_t t_hostMs,
                        vm_result_t * t_res ) {

  uint32_t argv[1] = { 0 };
  t_i->hostUs      = 0;
  t_i->hostMaxUs   = (uint64_t)t_hostMs * 1000u;
  t_i->hostMs      = t_hostMs;
  t_i->timeOver    = false;
  wasm_runtime_clear_exception( t_i->wi );
  wasm_runtime_set_instruction_count_limit( t_i->env, (int)t_insns );
  bool ok        = wasm_runtime_call_wasm( t_i->env, t_f, 0, argv );
  int  left      = wasm_runtime_get_instruction_count_limit( t_i->env );  // written back by patch 0001
  t_res->insns   = t_insns - (uint32_t)( left > 0 ? left : 0 );
  t_res->hostUs  = t_i->hostUs > UINT32_MAX ? UINT32_MAX : (uint32_t)t_i->hostUs;
  if ( ok ) {

    t_res->status = VM_OK;
    t_res->ret    = (int32_t)argv[0];
    return VM_OK;
  }
  const char * exc = plain( wasm_runtime_get_exception( t_i->wi ) );
  if ( t_i->timeOver ) {

    resultSet( t_res, VM_BUDGET_TIME, "import time over %u ms", (unsigned)t_hostMs );
  }
  else if ( 0 == strcmp( exc, "instruction limit exceeded" ) ) {

    resultSet( t_res, VM_BUDGET_INSNS, "%u instructions", (unsigned)t_insns );
  }
  else {

    resultSet( t_res, VM_TRAP, "%s", exc );
  }
  return t_res->status;
}

// R7: cz_abi() returns kVmAbi, run once on a temporary instance without a host.
static bool checkAbi( vm_module_t * t_m, vm_result_t * t_res ) {

  if ( !instMake( &m_probe, t_m, t_res ) ) {

    return false;
  }
  wasm_function_inst_t f = wasm_runtime_lookup_function( m_probe.wi, "cz_abi" );
  vm_result_t          r;
  memset( &r, 0, sizeof r );
  bool ok = f && VM_OK == run( &m_probe, f, kAbiInsns, 0, &r ) && kVmAbi == r.ret;
  if ( !ok ) {

    if ( VM_OK == r.status ) {

      resultSet( t_res, VM_INVALID, "cz_abi() returned %d, expected %d", (int)r.ret, kVmAbi );
    }
    else {

      resultSet( t_res, VM_INVALID, "cz_abi(): %.60s", f ? r.msg : "missing" );
    }
  }
  instRelease( &m_probe );
  return ok;
}

vm_module_t * vmModuleLoad( const uint8_t * t_bytes, size_t t_len, vm_result_t * t_res ) {

  vm_result_t scratch;
  vm_result_t * res = t_res ? t_res : &scratch;
  memset( res, 0, sizeof *res );
  if ( !m_ready && ERR_OK != vmInit() ) {

    resultSet( res, VM_NO_MEMORY, "the code VM did not start (no memory)" );  // vmInit fails for nothing else
    return NULL;
  }
  vm_module_t * m = NULL;
  for ( size_t k = 0; k < kVmMaxModules && !m; ++k ) {

    m = m_modules[k].used ? NULL : &m_modules[k];
  }
  if ( !m ) {

    resultSet( res, VM_NO_MEMORY, "more than %d modules", kVmMaxModules );
    return NULL;
  }
  scan_t s;
  memset( &s, 0, sizeof s );
  s.msg = res->msg;
  if ( !scanModule( &s, t_bytes, t_len ) ) {

    res->status = VM_INVALID;
    return NULL;
  }
  // WAMR may write into the bytes while loading; with wasm_binary_freeable it copies what it keeps, so the copy goes.
  m_allocFailed   = false;
  uint8_t * copy  = blockAlloc( (uint32_t)t_len );
  LoadArgs  args  = { .name = m_moduleName, .wasm_binary_freeable = true };
  char      err[128];
  if ( !copy ) {

    resultSet( res, VM_NO_MEMORY, "the code VM's memory is used up" );
    return NULL;
  }
  memcpy( copy, t_bytes, t_len );
  m->wm = wasm_runtime_load_ex( copy, (uint32_t)t_len, &args, err, sizeof err );
  blockFree( copy );
  if ( !m->wm ) {

    resultSet( res, m_allocFailed ? VM_NO_MEMORY : VM_INVALID, "%s",
               m_allocFailed ? "the code VM's memory is used up" : plain( err ) );
    return NULL;
  }
  m->has   = s.has;
  m->insts = 0;
  m->used  = true;
  if ( !checkAbi( m, res ) ) {

    vmModuleFree( m );
    return NULL;
  }
  return m;
}

void vmModuleFree( vm_module_t * t_m ) {

  if ( !t_m || !t_m->used ) {

    return;
  }
  for ( size_t k = 0; k < kVmMaxInstances && t_m->insts; ++k ) {

    if ( m_insts[k].used && t_m == m_insts[k].mod ) {

      logWrite( HAL_LOG_ERROR, "code VM: a module was freed before its instance" );
      instRelease( &m_insts[k] );  // never leave an instance on an unloaded module
    }
  }
  wasm_runtime_unload( t_m->wm );
  memset( t_m, 0, sizeof *t_m );
}

bool vmModuleHas( const vm_module_t * t_m, vm_fn_t t_fn ) {

  return t_m && t_m->used && (unsigned)t_fn < (unsigned)VM_FN_COUNT && ( t_m->has & ( 1u << t_fn ) );
}

vm_inst_t * vmInstNew( vm_module_t * t_m, const vm_host_t * t_host, void * t_ctx, vm_result_t * t_res ) {

  vm_result_t scratch;
  vm_result_t * res = t_res ? t_res : &scratch;
  memset( res, 0, sizeof *res );
  if ( !m_ready || !t_m || !t_m->used || !t_host ) {

    resultSet( res, VM_UNAVAILABLE, "no module" );
    return NULL;
  }
  vm_inst_t * i = NULL;
  for ( size_t k = 0; k < kVmMaxInstances && !i; ++k ) {

    i = m_insts[k].used ? NULL : &m_insts[k];
  }
  if ( !i ) {

    resultSet( res, VM_NO_MEMORY, "more than %d instances", kVmMaxInstances );
    return NULL;
  }
  if ( !instMake( i, t_m, res ) ) {

    res->status = VM_NO_MEMORY;  // the module instantiated once already (R7): only memory can be missing
    return NULL;
  }
  i->host = t_host;
  i->ctx  = t_ctx;
  return i;
}

void vmInstFree( vm_inst_t * t_i ) {

  if ( t_i && t_i->used ) {

    instRelease( t_i );
  }
}

vm_status_t vmCall( vm_inst_t * t_i, vm_fn_t t_fn, vm_result_t * t_res ) {

  vm_result_t scratch;
  vm_result_t * res = t_res ? t_res : &scratch;
  memset( res, 0, sizeof *res );
  if ( !t_i || !t_i->used ) {

    resultSet( res, VM_DEAD, "no instance" );
    return VM_DEAD;
  }
  if ( t_i->dead ) {

    resultSet( res, VM_DEAD, "stopped earlier: %.60s", t_i->why );
    return VM_DEAD;
  }
  if ( (unsigned)t_fn >= (unsigned)VM_FN_COUNT || !t_i->fns[t_fn] ) {

    res->status = VM_MISSING;
    return VM_MISSING;
  }
  vm_status_t s = run( t_i, t_i->fns[t_fn], g_vmBudget[t_fn].insns, g_vmBudget[t_fn].hostMs, res );
  if ( VM_OK != s ) {

    t_i->dead = true;
    snprintf( t_i->why, sizeof t_i->why, "%s", res->msg );
  }
  if ( VM_FN_STOP == t_fn ) {

    res->ret = 0;  // drv_stop returns nothing
  }
  return s;
}

#endif
