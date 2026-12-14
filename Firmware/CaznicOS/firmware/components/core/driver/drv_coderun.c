// drv_coderun.c – Host callbacks of the code VM and the native back end (M23 contract §2.5). Every bus import is
// checked here in one place, in this order: the bus it belongs to, lengths, aux addresses, the hold table. Then it goes
// to a drv_bus_t: the real buses, a test transcript or drv.test's traced bus, so the vector rules and the device run
// the same code.
#include "driver/drv_coderun.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "base/log.h"
#include "base/mem.h"
#include "caznic_driver.h"
#include "services/i2cbus.h"
#include "services/safety.h"
#include "services/spibus.h"
#include "services/storage.h"
#include "services/uartport.h"

static const uint8_t kZeros[kCodeXferMax];  // what goes out of SPI when the package passes no tx

// ---------------------------------------------------------------- module cache

struct code_mod {
  char          id[kDrvIdMax + 1];
  char          sha256[kSha256Hex + 1];
  vm_module_t * vm;
  uint8_t       refs;
};

static code_mod_t m_mods[kVmMaxModules];

static void failRes( vm_result_t * t_res, vm_status_t t_status, const char * t_msg ) {

  memset( t_res, 0, sizeof *t_res );
  t_res->status = t_status;
  snprintf( t_res->msg, sizeof t_res->msg, "%s", t_msg );
}

static code_mod_t * modFind( const char * t_id, const char * t_sha ) {

  for ( int k = 0; k < kVmMaxModules; ++k ) {

    if ( m_mods[k].refs && 0 == strcmp( m_mods[k].id, t_id ) && 0 == strcmp( m_mods[k].sha256, t_sha ) ) {

      return &m_mods[k];
    }
  }
  return NULL;
}

// Loads the module into slot t_slot; the bytes must hash to t_sha (a file may have been replaced underneath).
static bool modLoad( code_mod_t * t_slot, const char * t_id, const char * t_sha, const uint8_t * t_bytes, size_t t_len,
                     vm_result_t * t_res ) {

  char hex[kSha256Hex + 1];
  codecSha256Hex( t_bytes, t_len, hex );
  if ( 0 != strcmp( hex, t_sha ) ) {

    failRes( t_res, VM_INVALID, "the module does not match code.wasm_sha256" );
    return false;
  }
  t_slot->vm = vmModuleLoad( t_bytes, t_len, t_res );
  if ( !t_slot->vm ) {

    return false;
  }
  strCopy( t_slot->id, sizeof t_slot->id, t_id );
  strCopy( t_slot->sha256, sizeof t_slot->sha256, t_sha );
  t_slot->refs = 1;
  return true;
}

static code_mod_t * modAcquire( const char * t_id, const char * t_sha, const uint8_t * t_bytes, size_t t_len,
                                vm_result_t * t_res ) {

  code_mod_t * m = modFind( t_id, t_sha );
  if ( m ) {

    m->refs++;
    return m;
  }
  for ( int k = 0; k < kVmMaxModules && !m; ++k ) {

    m = m_mods[k].refs ? NULL : &m_mods[k];
  }
  if ( !m ) {

    failRes( t_res, VM_NO_MEMORY, "too many code modules loaded" );
    return NULL;
  }
  uint8_t * file = NULL;
  size_t    len  = t_len;
  if ( !t_bytes ) {

    err_t err = storageReadBin( kStorageDrvDir, t_id, ".wasm", kVmWasmMax, &file, &len );
    if ( ERR_OK != err ) {

      char msg[kVmMsgMax];
      snprintf( msg, sizeof msg, "/drv/%s.wasm: %s", t_id, ERR_NOT_FOUND == err ? "missing" : errName( err ) );
      failRes( t_res, ERR_NO_MEMORY == err ? VM_NO_MEMORY : VM_INVALID, msg );
      return NULL;
    }
  }
  bool ok = modLoad( m, t_id, t_sha, t_bytes ? t_bytes : file, len, t_res );
  memFree( file );  // the VM keeps its own copy
  return ok ? m : NULL;
}

static void modRelease( code_mod_t * t_m ) {

  if ( t_m && t_m->refs && 0 == --t_m->refs ) {

    vmModuleFree( t_m->vm );
    memset( t_m, 0, sizeof *t_m );
  }
}

int codeModCount( void ) {

  int n = 0;
  for ( int k = 0; k < kVmMaxModules; ++k ) {

    n += m_mods[k].refs ? 1 : 0;
  }
  return n;
}

void codeModReset( void ) {

  for ( int k = 0; k < kVmMaxModules; ++k ) {

    if ( m_mods[k].refs ) {

      vmModuleFree( m_mods[k].vm );
    }
  }
  memset( m_mods, 0, sizeof m_mods );
}

// ---------------------------------------------------------------- the real buses

static err_t realXfer( drv_bus_t * t_bus, uint8_t t_addr, bool t_aux, const uint8_t * t_w, size_t t_wn, uint8_t * t_r,
                       size_t t_rn ) {

  (void)t_aux;
  return i2cbusXfer( t_bus->muxCh, t_addr, t_w, t_wn, t_r, t_rn );
}

static err_t realIo( drv_bus_t * t_bus, drv_io_t * t_io ) {

  spibus_dev_t dev = { .hz = t_bus->spiHz, .mode = t_bus->spiMode, .cs = t_bus->spiCs, .dc = -1 };
  switch ( t_io->kind ) {

    case DRV_IO_SPI:
      if ( t_io->duplex || !t_io->rn ) return spibusXferEx( &dev, t_io->w, t_io->duplex ? t_io->r : NULL, t_io->wn, t_io->keepCs );
      return spibusXferEx( &dev, kZeros, t_io->r, t_io->rn, t_io->keepCs );  // a read clocks out zeros
    case DRV_IO_TX: return uartportWrite( t_io->w, t_io->wn );
    case DRV_IO_RX: return uartportRead( t_io->r, t_io->rn, t_io->until, t_io->timeoutUs, &t_io->got );
    default: return ERR_BAD_ARGS;
  }
}

static size_t realAvailable( drv_bus_t * t_bus ) {

  (void)t_bus;
  return uartportAvailable();
}

// ---------------------------------------------------------------- setup

void codeRunSetup( code_run_t * t_r, const drv_model_t * t_m, uint8_t t_addr, int8_t t_muxCh, uint8_t t_cs ) {

  memset( t_r, 0, sizeof *t_r );
  strCopy( t_r->id, sizeof t_r->id, t_m->id );
  strCopy( t_r->sha256, sizeof t_r->sha256, t_m->sha256 );
  t_r->backend  = t_m->backend;
  t_r->actuator = t_m->actuator;
  t_r->bus      = t_m->bus;
  t_r->addr     = t_addr;
  t_r->muxCh    = t_muxCh;
  t_r->auxCount = t_m->auxCount;
  memcpy( t_r->aux, t_m->aux, sizeof t_r->aux );
  t_r->spiHz      = t_m->spi.hz;
  t_r->spiMode    = t_m->spi.mode;
  t_r->spiCs      = t_cs;
  t_r->inCount    = t_m->inCount;
  t_r->outCount   = t_m->outCount;
  t_r->paramCount = t_m->paramCount;
  memcpy( t_r->paramType, t_m->paramType, sizeof t_r->paramType );
  for ( uint8_t k = 0; k < t_m->outCount; ++k ) {

    t_r->outType[k] = t_m->outputs[k].type;
  }
  for ( uint8_t k = 0; k < t_m->inCount; ++k ) {

    t_r->in[k] = codeRunIn( (float)t_m->inputs[k].def, true );
  }
  t_r->real = ( drv_bus_t ){ .xfer = realXfer, .io = realIo, .available = realAvailable, .muxCh = t_muxCh,
                             .spiHz = t_r->spiHz, .spiMode = t_r->spiMode, .spiCs = t_cs };
  t_r->logTokens = kCodeLogBurst;
  t_r->curFn     = VM_FN_COUNT;
}

vm_in_t codeRunIn( float t_num, bool t_valid ) {

  // A cast of a float outside the integer range is undefined: such values (and NaN) give bits 0.
  uint32_t bits = t_num >= 0.0f && t_num < 4294967296.0f ? (uint32_t)t_num : 0;
  return ( vm_in_t ){ .valid = t_valid, .num = t_num, .bits = bits };
}

void codeRunParams( code_run_t * t_r, const param_val_t * t_vals ) {

  for ( uint8_t k = 0; k < t_r->paramCount; ++k ) {

    t_r->paramNum[k] = t_vals[k].num;
    strCopy( t_r->paramText[k], sizeof t_r->paramText[k], PT_TEXT == t_r->paramType[k] && t_vals[k].str ? t_vals[k].str : "" );
  }
}

uint64_t codeRunNowUs( const code_run_t * t_r ) {

  const drv_bus_t * b = t_r->via ? t_r->via : &t_r->real;
  return b->virtualTime ? b->nowUs : i2cbusNowUs();
}

// ---------------------------------------------------------------- bus imports

static int32_t czErr( err_t t_err ) {

  switch ( t_err ) {

    case ERR_OK: return CZ_OK;
    case ERR_NACK: return CZ_ERR_NACK;
    case ERR_TIMEOUT: return CZ_ERR_TIMEOUT;
    default: return CZ_ERR_BUS;
  }
}

static bool busOf( uint8_t t_kind, uint8_t t_bus ) {

  switch ( t_kind ) {

    case VM_IO_I2C_WRITE:
    case VM_IO_I2C_READ:
    case VM_IO_I2C_WRITE_READ:
    case VM_IO_I2C_AUX: return DRV_BUS_I2C == t_bus;
    case VM_IO_SPI: return DRV_BUS_SPI == t_bus;
    default: return DRV_BUS_UART == t_bus;
  }
}

static bool len1( uint32_t t_n ) { return t_n >= 1 && t_n <= kCodeXferMax; }
static bool len0( uint32_t t_n ) { return t_n <= kCodeXferMax; }

static bool lengthsOk( const vm_io_t * t_io ) {

  switch ( t_io->kind ) {

    case VM_IO_I2C_WRITE:
    case VM_IO_UART_WRITE: return len1( t_io->wn ) && t_io->w;
    case VM_IO_I2C_READ:
    case VM_IO_UART_READ: return len1( t_io->rn ) && t_io->r;
    case VM_IO_I2C_WRITE_READ: return len1( t_io->wn ) && t_io->w && len0( t_io->rn ) && ( !t_io->rn || t_io->r );
    case VM_IO_I2C_AUX:
      return len0( t_io->wn ) && len0( t_io->rn ) && ( t_io->wn || t_io->rn ) && ( !t_io->wn || t_io->w ) && ( !t_io->rn || t_io->r );
    case VM_IO_SPI: return len1( t_io->wn ) && t_io->wn == t_io->rn;
    default: return true;
  }
}

static bool auxOk( const code_run_t * t_r, uint8_t t_addr ) {

  for ( uint8_t k = 0; k < t_r->auxCount; ++k ) {

    if ( t_r->aux[k] == t_addr ) {

      return true;
    }
  }
  return false;
}

// The hold table (§2.5): code is opaque, so only shapes that cannot command anything pass. A one-byte write before a
// read selects a register; whether a device treats it as a command is the named residual risk (contract §5 item 10).
static bool allowedWhileHeld( const vm_io_t * t_io ) {

  switch ( t_io->kind ) {

    case VM_IO_I2C_READ:
    case VM_IO_UART_READ:
    case VM_IO_UART_AVAILABLE: return true;
    case VM_IO_I2C_WRITE_READ:
    case VM_IO_I2C_AUX: return t_io->rn >= 1 && t_io->wn <= 1;
    case VM_IO_SPI: return NULL == t_io->w;
    default: return false;
  }
}

static int32_t doI2c( code_run_t * t_r, drv_bus_t * t_b, vm_io_t * t_io ) {

  bool            aux  = VM_IO_I2C_AUX == t_io->kind;
  uint8_t         addr = aux ? t_io->addr : t_r->addr;
  const uint8_t * w    = VM_IO_I2C_READ == t_io->kind ? NULL : t_io->w;
  size_t          wn   = VM_IO_I2C_READ == t_io->kind ? 0 : t_io->wn;
  size_t          rn   = VM_IO_I2C_WRITE == t_io->kind ? 0 : t_io->rn;
  uint64_t        t0   = codeRunNowUs( t_r );
  err_t           err  = t_b->xfer ? t_b->xfer( t_b, addr, aux, w, wn, t_io->r, rn ) : ERR_BUS;
  if ( t_b->trace ) {

    t_b->trace( t_b, addr, aux, w, wn, ERR_OK == err ? t_io->r : NULL, rn, (uint32_t)( codeRunNowUs( t_r ) - t0 ), err );
  }
  return czErr( err );
}

static err_t busIo( code_run_t * t_r, drv_bus_t * t_b, drv_io_t * t_io ) {

  uint64_t t0  = codeRunNowUs( t_r );
  err_t    err = t_b->io ? t_b->io( t_b, t_io ) : ERR_BUS;
  if ( t_b->traceIo ) {

    t_b->traceIo( t_b, t_io, (uint32_t)( codeRunNowUs( t_r ) - t0 ), err );
  }
  return err;
}

// SPI: tx and rx → one full-duplex transfer; tx only → a write; rx only → a read (zeros go out); neither → zeros.
static int32_t doSpi( code_run_t * t_r, drv_bus_t * t_b, vm_io_t * t_io ) {

  bool     keep = 0 != ( t_io->flags & CZ_SPI_KEEP_CS );
  drv_io_t io   = { .kind = DRV_IO_SPI, .dc = -1, .until = -1, .keepCs = keep };
  io.duplex     = t_io->w && t_io->r;
  io.w          = t_io->w ? t_io->w : t_io->r ? NULL : kZeros;
  io.wn         = io.w ? t_io->wn : 0;
  io.r          = t_io->r;
  io.rn         = t_io->r ? t_io->rn : 0;
  err_t err     = busIo( t_r, t_b, &io );
  t_r->keptCs   = t_r->keptCs || keep;
  return czErr( err );
}

static int32_t doUart( code_run_t * t_r, drv_bus_t * t_b, vm_io_t * t_io ) {

  if ( VM_IO_UART_AVAILABLE == t_io->kind ) {

    size_t n = t_b->available ? t_b->available( t_b ) : 0;
    return (int32_t)( n > INT32_MAX ? INT32_MAX : n );
  }
  if ( VM_IO_UART_WRITE == t_io->kind ) {

    drv_io_t io = { .kind = DRV_IO_TX, .dc = -1, .w = t_io->w, .wn = t_io->wn, .until = -1 };
    return czErr( busIo( t_r, t_b, &io ) );
  }
  uint32_t ms  = t_io->timeoutMs < kCodeUartMaxMs ? t_io->timeoutMs : kCodeUartMaxMs;
  drv_io_t io  = { .kind = DRV_IO_RX, .dc = -1, .r = t_io->r, .rn = t_io->rn, .until = -1, .timeoutUs = ms * 1000u };
  err_t    err = busIo( t_r, t_b, &io );
  return ERR_OK == err || ERR_TIMEOUT == err ? (int32_t)io.got : czErr( err );  // a timeout returns what came
}

// Held now: by its node (the io task sets held at any time), or, where no node holds it (drv.test, the STOP job of a
// retired node), by safety itself. A vector run moves nothing and is never held by safety.
static bool heldNow( const code_run_t * t_r ) {

  const drv_bus_t * b = t_r->via ? t_r->via : &t_r->real;
  return t_r->held || ( t_r->actuator && !b->virtualTime && safetyActuatorsHeld() );
}

static void lockBus( uint8_t t_bus, bool t_lock ) {

  switch ( t_bus ) {

    case DRV_BUS_I2C: t_lock ? i2cbusLock() : i2cbusUnlock(); break;
    case DRV_BUS_SPI: t_lock ? spibusLock() : spibusUnlock(); break;
    case DRV_BUS_UART: t_lock ? uartportLock() : uartportUnlock(); break;
    default: break;
  }
}

static int32_t transfer( code_run_t * t_r, drv_bus_t * t_b, vm_io_t * t_io ) {

  if ( heldNow( t_r ) && VM_FN_SAFE != t_r->curFn && !allowedWhileHeld( t_io ) ) {

    return CZ_ERR_REFUSED;  // drv_safe may send: it is how the package holds the device
  }
  switch ( t_io->kind ) {

    case VM_IO_SPI: return doSpi( t_r, t_b, t_io );
    case VM_IO_UART_WRITE:
    case VM_IO_UART_READ:
    case VM_IO_UART_AVAILABLE: return doUart( t_r, t_b, t_io );
    default: return doI2c( t_r, t_b, t_io );
  }
}

static int32_t hostIo( void * t_ctx, vm_io_t * t_io ) {

  code_run_t * r = t_ctx;
  drv_bus_t *  b = r->via ? r->via : &r->real;
  t_io->waitUs   = 0;
  if ( !busOf( t_io->kind, r->bus ) ) {

    return CZ_ERR_UNSUPPORTED;  // code logic (bus none) gets it for every bus import
  }
  if ( !lengthsOk( t_io ) ) {

    return CZ_ERR_ARGS;
  }
  if ( VM_IO_I2C_AUX == t_io->kind && !auxOk( r, t_io->addr ) ) {

    return CZ_ERR_REFUSED;
  }
  // The bus lock stays taken across the hold check and the transfer (§2.5): a hold sets held before it takes the same
  // lock for its safe bytes, so a send either sees it or goes out before them. Not charged: the wait for that lock.
  // UART receive (it waits for bytes) and available only read and run unlocked.
  bool lock = !b->virtualTime && VM_IO_UART_READ != t_io->kind && VM_IO_UART_AVAILABLE != t_io->kind;
  if ( !lock ) {

    return transfer( r, b, t_io );
  }
  uint64_t t0 = i2cbusNowUs();
  lockBus( r->bus, true );
  uint64_t waited = i2cbusNowUs() - t0;
  t_io->waitUs    = waited > UINT32_MAX ? UINT32_MAX : (uint32_t)waited;
  int32_t res     = transfer( r, b, t_io );
  lockBus( r->bus, false );
  return res;
}

// ---------------------------------------------------------------- ports, parameters, log, store, time

static int32_t hostIn( void * t_ctx, uint32_t t_port, vm_in_t * t_v ) {

  code_run_t * r = t_ctx;
  if ( t_port >= r->inCount ) {

    return VM_HOST_TRAP;
  }
  *t_v = r->in[t_port];
  return 0;
}

static bool outFits( uint8_t t_kind, uint8_t t_type ) {

  switch ( t_kind ) {

    case VM_OUT_NUM: return VAL_NUM == t_type;
    case VM_OUT_BOOL: return VAL_BOOL == t_type;
    case VM_OUT_COLOR: return VAL_COLOR == t_type;
    case VM_OUT_TEXT: return VAL_TEXT == t_type;
    case VM_OUT_INVALID: return true;
    default: return false;
  }
}

// Copies at most t_max bytes of t_s, cut at a UTF-8 character boundary.
static void copyUtf8( char * t_dst, const char * t_s, size_t t_max ) {

  size_t n = strlen( t_s );
  if ( n > t_max ) {

    n = t_max;
    while ( n && 0x80 == ( (uint8_t)t_s[n] & 0xC0 ) ) {

      n--;  // t_s[n] continues a character that would be cut
    }
  }
  memcpy( t_dst, t_s, n );
  t_dst[n] = 0;
}

static int32_t hostOut( void * t_ctx, uint32_t t_port, const vm_out_t * t_v ) {

  code_run_t * r = t_ctx;
  if ( t_port >= r->outCount || !outFits( t_v->kind, r->outType[t_port] ) ) {

    return VM_HOST_TRAP;
  }
  code_out_t * o = &r->out[t_port];
  switch ( t_v->kind ) {

    case VM_OUT_INVALID: o->valid = false; break;
    case VM_OUT_NUM: *o = ( code_out_t ){ .valid = !isnan( t_v->num ), .num = t_v->num }; break;
    case VM_OUT_BOOL: *o = ( code_out_t ){ .valid = true, .num = t_v->bits ? 1.0f : 0.0f, .bits = t_v->bits ? 1u : 0u }; break;
    case VM_OUT_COLOR: *o = ( code_out_t ){ .valid = true, .num = (float)( t_v->bits & 0xFFFFFFu ), .bits = t_v->bits & 0xFFFFFFu }; break;
    default:
      copyUtf8( r->outText[t_port], t_v->text ? t_v->text : "", kTextMax - 1 );
      o->valid = true;
      break;
  }
  return 0;
}

static int32_t hostParam( void * t_ctx, uint32_t t_index, float * t_num, char * t_text, uint32_t t_cap ) {

  code_run_t * r = t_ctx;
  if ( t_index >= r->paramCount || ( PT_TEXT == r->paramType[t_index] ) != ( NULL != t_text ) ) {

    return VM_HOST_TRAP;  // out of range, or cz_param on a text parameter (and the reverse)
  }
  if ( !t_text ) {

    *t_num = r->paramNum[t_index];
    return 0;
  }
  const char * s = r->paramText[t_index];
  size_t       n = strlen( s );
  if ( t_cap ) {

    size_t c = n < t_cap - 1 ? n : t_cap - 1;
    memcpy( t_text, s, c );
    t_text[c] = 0;
  }
  return (int32_t)n;
}

static bool hostArmed( void * t_ctx ) { return !heldNow( t_ctx ); }

// At most kCodeLogBurst lines at once and one per kCodeLogEvery after that; dropped lines are counted.
static bool logToken( code_run_t * t_r ) {

  uint64_t now = codeRunNowUs( t_r );
  if ( now < t_r->logAtUs ) {

    t_r->logAtUs = now;  // a fresh virtual clock
  }
  uint64_t gained = ( now - t_r->logAtUs ) / kCodeLogEvery;
  if ( gained ) {

    t_r->logTokens = (uint8_t)( t_r->logTokens + gained > kCodeLogBurst ? kCodeLogBurst : t_r->logTokens + gained );
    t_r->logAtUs += gained * kCodeLogEvery;
  }
  if ( !t_r->logTokens ) {

    t_r->logDropped++;
    return false;
  }
  t_r->logTokens--;
  return true;
}

static void hostLog( void * t_ctx, const char * t_line ) {

  code_run_t * r = t_ctx;
  char         line[kCodeLogMax];
  if ( !logToken( r ) ) {

    return;
  }
  size_t n = 0;
  for ( ; t_line[n] && n < sizeof line - 1; ++n ) {

    uint8_t c = (uint8_t)t_line[n];
    line[n]   = c < 0x20 || 0x7F == c ? '?' : (char)c;  // one line per call: no newlines, no escapes
  }
  line[n] = 0;
  logWrite( HAL_LOG_INFO, "drv:%s %s: %s", r->id, r->node[0] ? r->node : "-", line );
  if ( r->logSink ) {

    r->logSink( r, line );
  }
}

static int32_t hostStoreGet( void * t_ctx, const char * t_key, uint8_t * t_buf, uint32_t t_cap ) {

  code_run_t * r = t_ctx;
  if ( !kvstoreKeyValid( t_key ) ) {

    return CZ_ERR_ARGS;
  }
  return r->store ? kvstoreGet( r->store, t_key, t_buf, t_cap ) : CZ_ERR_NOT_FOUND;
}

static int32_t hostStoreSet( void * t_ctx, const char * t_key, const uint8_t * t_buf, uint32_t t_len ) {

  code_run_t * r = t_ctx;
  if ( !kvstoreKeyValid( t_key ) ) {

    return CZ_ERR_ARGS;
  }
  return r->store ? kvstoreSet( r->store, t_key, t_buf, t_len ) : CZ_ERR_NOSPACE;
}

static uint64_t hostNowUs( void * t_ctx ) { return codeRunNowUs( t_ctx ); }

// Waits count fully as import time; in vector runs they only move the virtual clock.
static void hostDelayUs( void * t_ctx, uint32_t t_us ) {

  code_run_t * r = t_ctx;
  drv_bus_t *  b = r->via ? r->via : &r->real;
  uint32_t     us = t_us < kCodeDelayMax ? t_us : kCodeDelayMax;
  if ( b->virtualTime ) {

    b->nowUs += us;
  }
  else {

    i2cbusWaitUs( us );
  }
}

static const vm_host_t kHost = {
  .io = hostIo, .in = hostIn, .out = hostOut, .param = hostParam, .armed = hostArmed, .log = hostLog,
  .storeGet = hostStoreGet, .storeSet = hostStoreSet, .nowUs = hostNowUs, .delayUs = hostDelayUs,
};

// ---------------------------------------------------------------- instances and calls

void codeRunClose( code_run_t * t_r ) {

  vmInstFree( t_r->vm );
  drvNativeInstFree( t_r->nat );
  modRelease( t_r->mod );
  t_r->vm    = NULL;
  t_r->nat   = NULL;
  t_r->mod   = NULL;
  t_r->pkg   = NULL;
  t_r->alive = false;
}

vm_status_t codeRunOpen( code_run_t * t_r, const uint8_t * t_wasm, size_t t_len, vm_result_t * t_res ) {

  // The old module stays referenced until the new instance exists: a restart (a device retried every second) then
  // finds it in the cache instead of reading and checking the file again.
  code_mod_t * old = t_r->mod;
  t_r->mod         = NULL;
  codeRunClose( t_r );
  failRes( t_res, VM_OK, "" );
  if ( DRV_CODE_NATIVE == t_r->backend ) {

    t_r->pkg = drvNativeFind( t_r->id );
    t_r->nat = t_r->pkg ? drvNativeInstNew( t_r->pkg, &kHost, t_r, t_res ) : NULL;
    if ( !t_r->pkg ) {

      failRes( t_res, VM_UNAVAILABLE, "not compiled in" );
    }
  }
  else {

    t_r->mod = modAcquire( t_r->id, t_r->sha256, t_wasm, t_len, t_res );
    t_r->vm  = t_r->mod ? vmInstNew( t_r->mod->vm, &kHost, t_r, t_res ) : NULL;
    if ( t_r->mod && !t_r->vm ) {

      modRelease( t_r->mod );
      t_r->mod = NULL;
    }
  }
  modRelease( old );
  t_r->alive = t_r->vm || t_r->nat;
  return t_r->alive ? VM_OK : t_res->status;
}

bool codeRunHas( const code_run_t * t_r, vm_fn_t t_fn ) {

  if ( DRV_CODE_NATIVE == t_r->backend ) {

    return t_r->pkg && drvNativeHas( t_r->pkg, t_fn );
  }
  return t_r->mod && vmModuleHas( t_r->mod->vm, t_fn );
}

vm_status_t codeRunCall( code_run_t * t_r, vm_fn_t t_fn, vm_result_t * t_res ) {

  if ( !t_r->alive ) {

    failRes( t_res, VM_DEAD, "the instance is gone" );  // trapped earlier, or never made
    return t_res->status;
  }
  t_r->curFn     = (uint8_t)t_fn;
  vm_status_t st = DRV_CODE_NATIVE == t_r->backend ? drvNativeCall( t_r->nat, t_fn, t_res ) : vmCall( t_r->vm, t_fn, t_res );
  t_r->curFn     = VM_FN_COUNT;
  if ( t_r->keptCs ) {

    t_r->keptCs = false;
    spibusEndKeep();  // CZ_SPI_KEEP_CS: chip select rises when the drv_* function returns at the latest
  }
  if ( VM_TRAP == st || VM_BUDGET_INSNS == st || VM_BUDGET_TIME == st || VM_DEAD == st ) {

    t_r->alive = false;
  }
  return st;
}

// ---------------------------------------------------------------- results

static void fillErr( node_err_t * t_e, vm_fn_t t_fn, err_t t_err, const char * t_msg ) {

  const char * fn = vmFnName( t_fn );
  memset( t_e, 0, sizeof *t_e );
  strCopy( t_e->seq, sizeof t_e->seq, 0 == strncmp( fn, "drv_", 4 ) ? fn + 4 : fn );
  strCopy( t_e->op, sizeof t_e->op, fn );
  strCopy( t_e->code, sizeof t_e->code, errName( t_err ) );
  strCopy( t_e->msg, sizeof t_e->msg, t_msg );
}

static err_t fromReturn( int32_t t_ret ) {

  switch ( t_ret ) {

    case CZ_ERR_NACK: return ERR_NACK;
    case CZ_ERR_BUS: return ERR_BUS;
    case CZ_ERR_TIMEOUT: return ERR_TIMEOUT;
    case CZ_ERR_REFUSED: return ERR_REFUSED;
    case CZ_ERR_RANGE: return ERR_RANGE;
    default: return ERR_CHECK;
  }
}

err_t codeRunResult( vm_fn_t t_fn, const vm_result_t * t_res, node_err_t * t_err ) {

  err_t err;
  char  msg[sizeof t_err->msg];
  snprintf( msg, sizeof msg, "%.*s", (int) ( sizeof msg - 1 ), t_res->msg );
  switch ( t_res->status ) {

    case VM_OK:
      if ( t_res->ret >= 0 ) return ERR_OK;
      err = fromReturn( t_res->ret );
      snprintf( msg, sizeof msg, "%s returned %d", vmFnName( t_fn ), (int)t_res->ret );
      break;
    case VM_MISSING: return ERR_OK;
    case VM_TRAP:
    case VM_DEAD: err = ERR_TRAP; break;
    case VM_BUDGET_INSNS:
    case VM_BUDGET_TIME: err = ERR_BUDGET; break;
    case VM_NO_MEMORY: err = ERR_NO_MEMORY; break;
    case VM_INVALID: err = ERR_INVALID_DRIVER; break;
    default: err = ERR_UNSUPPORTED; break;
  }
  if ( t_err ) {

    fillErr( t_err, t_fn, err, msg );
  }
  return err;
}
