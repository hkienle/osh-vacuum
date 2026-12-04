// drv_native.c – The cz_* imports as C functions for packages compiled into the image, and the calls into them. Each
// import checks what the VM checks before the host sees it (lengths, NULL where wasm would see a bad pointer,
// unterminated strings), calls the same host callback the VM would, and charges the time it took to the call. A trap
// or an exhausted import-time budget leaves the package through longjmp; the instance is dead afterwards, as in WAMR.
#include "driver/drv_native.h"

#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "caznic_driver.h"

enum { kNativeInsts = 8 };

struct drv_native_inst {
  const drv_native_pkg_t * pkg;
  const vm_host_t *        host;
  void *                   ctx;
  bool                     used;
  bool                     dead;  // a call trapped or ran out of budget
};

typedef struct {
  drv_native_inst_t * inst;
  jmp_buf             jump;
  uint64_t            hostUs;   // time this call spent in imports
  uint64_t            limitUs;  // g_vmBudget[fn].hostMs
  uint32_t            limitMs;
  vm_status_t         status;   // why the call was left early
  char                msg[kVmMsgMax];
} native_call_t;

enum { kNativeAdded = 8 };

static drv_native_inst_t        m_insts[kNativeInsts];
static native_call_t *          m_call;  // the call running now (calls never nest: one job runs at a time)
static const drv_native_pkg_t * m_added[kNativeAdded];

const drv_native_pkg_t * drvNativeFind( const char * t_id ) {

  for ( size_t k = 0; t_id && k < kNativeAdded; ++k ) {

    if ( m_added[k] && 0 == strcmp( m_added[k]->id, t_id ) ) {

      return m_added[k];
    }
  }
  for ( size_t k = 0; t_id && k < g_drvNativePkgCount; ++k ) {

    if ( 0 == strcmp( g_drvNativePkgs[k].id, t_id ) ) {

      return &g_drvNativePkgs[k];
    }
  }
  return NULL;
}

bool drvNativeAdd( const drv_native_pkg_t * t_pkg ) {

  for ( size_t k = 0; k < kNativeAdded; ++k ) {

    if ( !m_added[k] || m_added[k] == t_pkg ) {

      m_added[k] = t_pkg;
      return true;
    }
  }
  return false;
}

void drvNativeClearAdded( void ) { memset( m_added, 0, sizeof m_added ); }

// strlen that reads at most t_max bytes; t_max when no terminator came first (strnlen is POSIX, not C11).
static size_t textLen( const char * t_s, size_t t_max ) {

  size_t n = 0;
  while ( n < t_max && t_s[n] ) {

    ++n;
  }
  return n;
}

static void setResult( vm_result_t * t_res, vm_status_t t_status, const char * t_msg ) {

  if ( t_res ) {

    memset( t_res, 0, sizeof *t_res );
    t_res->status = t_status;
    snprintf( t_res->msg, sizeof t_res->msg, "%s", t_msg );
  }
}

drv_native_inst_t * drvNativeInstNew( const drv_native_pkg_t * t_pkg, const vm_host_t * t_host, void * t_ctx,
                                      vm_result_t * t_res ) {

  drv_native_inst_t * free = NULL;
  for ( int k = kNativeInsts - 1; k >= 0; --k ) {

    if ( m_insts[k].used && m_insts[k].pkg == t_pkg ) {

      setResult( t_res, VM_NO_MEMORY, "runs natively: one instance at a time" );
      return NULL;  // its globals are the instance
    }
    free = m_insts[k].used ? free : &m_insts[k];
  }
  if ( !free || !t_pkg || !t_host ) {

    setResult( t_res, VM_NO_MEMORY, "no native instance left" );
    return NULL;
  }
  *free = ( drv_native_inst_t ){ .pkg = t_pkg, .host = t_host, .ctx = t_ctx, .used = true };
  setResult( t_res, VM_OK, "" );
  return free;
}

void drvNativeInstFree( drv_native_inst_t * t_i ) {

  if ( t_i ) {

    memset( t_i, 0, sizeof *t_i );
  }
}

bool drvNativeHas( const drv_native_pkg_t * t_pkg, vm_fn_t t_fn ) {

  const drv_native_fns_t * f = &t_pkg->fns;
  switch ( t_fn ) {

    case VM_FN_DETECT: return NULL != f->detect;
    case VM_FN_INIT: return NULL != f->init;
    case VM_FN_POLL: return NULL != f->poll;
    case VM_FN_WRITE: return NULL != f->write;
    case VM_FN_STOP: return NULL != f->stop;
    case VM_FN_SAFE: return NULL != f->safe;
    default: return false;
  }
}

// ---------------------------------------------------------------- leaving a call

static void leave( vm_status_t t_status, const char * t_fmt, ... ) __attribute__( ( noreturn, format( printf, 2, 3 ) ) );

static void leave( vm_status_t t_status, const char * t_fmt, ... ) {

  va_list ap;
  va_start( ap, t_fmt );
  vsnprintf( m_call->msg, sizeof m_call->msg, t_fmt, ap );
  va_end( ap );
  m_call->status = t_status;
  longjmp( m_call->jump, 1 );
}

static const vm_host_t * host( void ) { return m_call->inst->host; }
static void *            ctx( void ) { return m_call->inst->ctx; }

// Charges the time since t_t0, bus-lock waits excluded, and ends the call once the budget is used up.
static void charge( uint64_t t_t0, uint32_t t_waitUs ) {

  uint64_t dt = host()->nowUs( ctx() ) - t_t0;
  m_call->hostUs += dt > t_waitUs ? dt - t_waitUs : 0;
  if ( m_call->hostUs > m_call->limitUs ) {

    leave( VM_BUDGET_TIME, "import time over %u ms", (unsigned)m_call->limitMs );
  }
}

static void trapIf( int32_t t_r, const char * t_name ) {

  if ( VM_HOST_TRAP == t_r ) {

    leave( VM_TRAP, "cz_%s: refused by the host", t_name );
  }
}

// ---------------------------------------------------------------- bus imports

static int io( const char * t_name, vm_io_t * t_io ) {

  if ( !m_call ) {

    return CZ_ERR_ARGS;  // only drv_* functions called by the host may use imports
  }
  if ( t_io->wn > CZ_XFER_MAX || t_io->rn > CZ_XFER_MAX ) {

    return CZ_ERR_ARGS;  // as the VM: never reaches the host
  }
  uint64_t t0 = host()->nowUs( ctx() );
  t_io->waitUs = 0;
  int32_t r    = host()->io( ctx(), t_io );
  charge( t0, t_io->waitUs );
  trapIf( r, t_name );
  return r;
}

int cz_i2c_write( const uint8_t * d, size_t n ) {

  vm_io_t t = { .kind = VM_IO_I2C_WRITE, .w = d, .wn = (uint32_t)( n > CZ_XFER_MAX ? CZ_XFER_MAX + 1 : n ) };
  return io( "i2c_write", &t );
}

int cz_i2c_read( uint8_t * d, size_t n ) {

  vm_io_t t = { .kind = VM_IO_I2C_READ, .r = d, .rn = (uint32_t)( n > CZ_XFER_MAX ? CZ_XFER_MAX + 1 : n ) };
  return io( "i2c_read", &t );
}

int cz_i2c_write_read( const uint8_t * w, size_t wn, uint8_t * r, size_t rn ) {

  vm_io_t t = { .kind = VM_IO_I2C_WRITE_READ,
                .w    = w,
                .wn   = (uint32_t)( wn > CZ_XFER_MAX ? CZ_XFER_MAX + 1 : wn ),
                .r    = r,
                .rn   = (uint32_t)( rn > CZ_XFER_MAX ? CZ_XFER_MAX + 1 : rn ) };
  return io( "i2c_write_read", &t );
}

int cz_i2c_aux( uint8_t addr, const uint8_t * w, size_t wn, uint8_t * r, size_t rn ) {

  vm_io_t t = { .kind = VM_IO_I2C_AUX,
                .addr = addr,
                .w    = w,
                .wn   = (uint32_t)( wn > CZ_XFER_MAX ? CZ_XFER_MAX + 1 : wn ),
                .r    = r,
                .rn   = (uint32_t)( rn > CZ_XFER_MAX ? CZ_XFER_MAX + 1 : rn ) };
  return io( "i2c_aux", &t );
}

int cz_spi_transfer( const uint8_t * tx, uint8_t * rx, size_t n, uint32_t flags ) {

  uint32_t len = (uint32_t)( n > CZ_XFER_MAX ? CZ_XFER_MAX + 1 : n );
  vm_io_t  t   = { .kind = VM_IO_SPI, .flags = flags, .w = tx, .wn = len, .r = rx, .rn = len };
  return io( "spi_transfer", &t );
}

int cz_uart_write( const uint8_t * d, size_t n ) {

  vm_io_t t = { .kind = VM_IO_UART_WRITE, .w = d, .wn = (uint32_t)( n > CZ_XFER_MAX ? CZ_XFER_MAX + 1 : n ) };
  return io( "uart_write", &t );
}

int cz_uart_read( uint8_t * d, size_t max, uint32_t timeout_ms ) {

  vm_io_t t = { .kind = VM_IO_UART_READ, .r = d, .rn = (uint32_t)( max > CZ_XFER_MAX ? CZ_XFER_MAX + 1 : max ), .timeoutMs = timeout_ms };
  return io( "uart_read", &t );
}

int cz_uart_available( void ) {

  vm_io_t t = { .kind = VM_IO_UART_AVAILABLE };
  return io( "uart_available", &t );
}

// ---------------------------------------------------------------- ports and parameters

static void getIn( const char * t_name, int t_p, vm_in_t * t_v ) {

  memset( t_v, 0, sizeof *t_v );
  if ( !m_call ) {

    return;
  }
  uint64_t t0 = host()->nowUs( ctx() );
  int32_t  r  = host()->in( ctx(), (uint32_t)t_p, t_v );
  charge( t0, 0 );
  trapIf( r, t_name );
}

float cz_in( int p ) {

  vm_in_t v;
  getIn( "in", p, &v );
  return v.num;
}

bool cz_in_bool( int p ) {

  vm_in_t v;
  getIn( "in_bool", p, &v );
  return 0 != v.bits;
}

uint32_t cz_in_color( int p ) {

  vm_in_t v;
  getIn( "in_color", p, &v );
  return v.bits;
}

bool cz_in_valid( int p ) {

  vm_in_t v;
  getIn( "in_valid", p, &v );
  return v.valid;
}

static void putOut( const char * t_name, int t_p, const vm_out_t * t_v ) {

  if ( !m_call ) {

    return;
  }
  uint64_t t0 = host()->nowUs( ctx() );
  int32_t  r  = host()->out( ctx(), (uint32_t)t_p, t_v );
  charge( t0, 0 );
  trapIf( r, t_name );
}

void cz_out( int p, float v ) { putOut( "out", p, &( vm_out_t ){ .kind = VM_OUT_NUM, .num = v } ); }

void cz_out_bool( int p, bool b ) { putOut( "out_bool", p, &( vm_out_t ){ .kind = VM_OUT_BOOL, .bits = b ? 1u : 0u } ); }

void cz_out_color( int p, uint32_t c ) { putOut( "out_color", p, &( vm_out_t ){ .kind = VM_OUT_COLOR, .bits = c } ); }

// As the VM: an unterminated text (within kVmStrMax bytes) or a bad pointer traps.
void cz_out_text( int p, const char * s ) {

  if ( m_call && !s ) {

    leave( VM_TRAP, "cz_out_text: pointer out of range" );
  }
  if ( m_call && textLen( s, kVmStrMax ) >= kVmStrMax ) {

    leave( VM_TRAP, "cz_out_text: unterminated text" );
  }
  putOut( "out_text", p, &( vm_out_t ){ .kind = VM_OUT_TEXT, .text = s } );
}

void cz_out_invalid( int p ) { putOut( "out_invalid", p, &( vm_out_t ){ .kind = VM_OUT_INVALID } ); }

float cz_param( int i ) {

  float num = 0;
  if ( m_call ) {

    uint64_t t0 = host()->nowUs( ctx() );
    int32_t  r  = host()->param( ctx(), (uint32_t)i, &num, NULL, 0 );
    charge( t0, 0 );
    trapIf( r, "param" );
  }
  return num;
}

int cz_param_text( int i, char * buf, size_t n ) {

  float num = 0;
  if ( !m_call ) {

    return 0;
  }
  if ( n && !buf ) {

    leave( VM_TRAP, "cz_param_text: pointer out of range" );
  }
  uint64_t t0 = host()->nowUs( ctx() );
  int32_t  r  = host()->param( ctx(), (uint32_t)i, &num, buf, (uint32_t)( n > 0xFFFFu ? 0xFFFFu : n ) );
  charge( t0, 0 );
  trapIf( r, "param_text" );
  return r;
}

// ---------------------------------------------------------------- time and the rest

uint64_t cz_micros( void ) { return m_call ? host()->nowUs( ctx() ) : 0; }

uint32_t cz_millis( void ) { return (uint32_t)( cz_micros() / 1000u ); }

void cz_delay_us( uint32_t us ) {

  if ( m_call ) {

    uint64_t t0 = host()->nowUs( ctx() );
    host()->delayUs( ctx(), us );  // the host clamps it; the wait counts fully as import time
    charge( t0, 0 );
  }
}

bool cz_armed( void ) { return m_call && host()->armed( ctx() ); }

void cz_log( const char * msg ) {

  char line[kVmStrMax + 1];
  if ( !m_call ) {

    return;
  }
  if ( !msg ) {

    leave( VM_TRAP, "cz_log: pointer out of range" );
  }
  size_t n = textLen( msg, kVmStrMax );  // as the VM: at most kVmStrMax bytes are read, the rest is cut
  memcpy( line, msg, n );
  line[n]     = 0;
  uint64_t t0 = host()->nowUs( ctx() );
  host()->log( ctx(), line );
  charge( t0, 0 );
}

// A key the VM could not read as a terminated string is CZ_ERR_ARGS, not a trap.
static bool keyReadable( const char * t_name, const char * t_key ) {

  if ( !t_key ) {

    leave( VM_TRAP, "cz_%s: pointer out of range", t_name );
  }
  return textLen( t_key, kVmStrMax ) < kVmStrMax;
}

int cz_store_get( const char * key, void * buf, size_t n ) {

  if ( !m_call ) {

    return CZ_ERR_ARGS;
  }
  if ( n && !buf ) {

    leave( VM_TRAP, "cz_store_get: pointer out of range" );
  }
  if ( !keyReadable( "store_get", key ) ) {

    return CZ_ERR_ARGS;
  }
  uint64_t t0 = host()->nowUs( ctx() );
  int32_t  r  = host()->storeGet( ctx(), key, buf, (uint32_t)( n > 0xFFFFu ? 0xFFFFu : n ) );
  charge( t0, 0 );
  return r;
}

int cz_store_set( const char * key, const void * buf, size_t n ) {

  if ( !m_call ) {

    return CZ_ERR_ARGS;
  }
  if ( n && !buf ) {

    leave( VM_TRAP, "cz_store_set: pointer out of range" );
  }
  if ( !keyReadable( "store_set", key ) ) {

    return CZ_ERR_ARGS;
  }
  uint64_t t0 = host()->nowUs( ctx() );
  int32_t  r  = host()->storeSet( ctx(), key, buf, (uint32_t)( n > 0xFFFFu ? 0xFFFFu : n ) );
  charge( t0, 0 );
  return r;
}

// ---------------------------------------------------------------- calls

static int callStop( const drv_native_fns_t * t_f ) {

  t_f->stop();
  return 0;
}

vm_status_t drvNativeCall( drv_native_inst_t * t_i, vm_fn_t t_fn, vm_result_t * t_res ) {

  if ( !t_i || !t_i->used ) {

    setResult( t_res, VM_UNAVAILABLE, "no native instance" );
    return t_res->status;
  }
  if ( t_i->dead ) {

    setResult( t_res, VM_DEAD, "an earlier call trapped or ran out of budget" );
    return t_res->status;
  }
  if ( (unsigned)t_fn >= VM_FN_COUNT || !drvNativeHas( t_i->pkg, t_fn ) ) {

    setResult( t_res, VM_MISSING, "" );
    return t_res->status;
  }
  // Static, not on the stack: it changes between setjmp and longjmp (locals would be indeterminate afterwards).
  static native_call_t     call;
  const drv_native_fns_t * f = &t_i->pkg->fns;
  memset( &call, 0, sizeof call );
  call.inst    = t_i;
  call.limitMs = g_vmBudget[t_fn].hostMs;
  call.limitUs = (uint64_t)call.limitMs * 1000u;
  setResult( t_res, VM_OK, "" );
  m_call = &call;
  if ( 0 == setjmp( call.jump ) ) {

    int r = VM_FN_DETECT == t_fn ? f->detect()
            : VM_FN_INIT == t_fn ? f->init()
            : VM_FN_POLL == t_fn ? f->poll()
            : VM_FN_WRITE == t_fn ? f->write()
            : VM_FN_SAFE == t_fn ? f->safe()
                                 : callStop( f );
    t_res->ret = r;
  }
  else {

    t_res->status = call.status;  // left through longjmp: a trap or an exhausted budget
    snprintf( t_res->msg, sizeof t_res->msg, "%s", call.msg );
    t_i->dead = true;
  }
  m_call        = NULL;
  t_res->hostUs = (uint32_t)( call.hostUs > UINT32_MAX ? UINT32_MAX : call.hostUs );
  t_res->insns  = 0;
  return t_res->status;
}
