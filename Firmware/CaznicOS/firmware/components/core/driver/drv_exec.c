// drv_exec.c – Interpreter loop: a frame per open block (sequence, then/else, until/repeat body, call), at most
// kDrvMaxDepth + 1 deep, which the loader guarantees statically. A runtime guard bounds the executed ops per run.
#include "driver/drv_exec.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "base/expr.h"
#include "base/hexbytes.h"
#include "driver/drv_load.h"
#include "services/i2cbus.h"
#include "services/safety.h"
#include "services/spibus.h"
#include "services/uartport.h"

enum { kWaitSliceUs = 1000 };  // an actuator's wait looks at the hold this often

typedef struct {
  drv_block_t blk;
  uint16_t    pc;
  uint16_t    op;       // index of the op that opened the frame, kDrvNone for the sequence itself
  uint16_t    iter;     // repeat counter
  uint64_t    startUs;  // until: start of the first try
} frame_t;

typedef struct {
  const drv_inst_t *  inst;
  const drv_model_t * m;
  drv_bus_t *         bus;
  node_err_t *        err;
  uint16_t            seq;
  frame_t             frames[kDrvMaxDepth + 1];
  int                 sp;
  uint32_t            ops;
  const uint8_t *     bufPtrs[kDrvMaxBufs];
  expr_env_t          env;
} run_t;

// ---------------------------------------------------------------- helpers

void drvOpPath( const drv_model_t * t_m, const drv_op_t * t_op, char * t_out, size_t t_size ) {

  const char * p     = drvStr( t_m, t_op->path );
  const char * slash = strchr( p + 1, '/' );
  p += '/' == *p;
  if ( slash && 0 == strncmp( slash, "/ops/", 5 ) ) {

    snprintf( t_out, t_size, "%.*s%s", (int)( slash - p ), p, slash + 4 );  // "poll" + "/4…"
    return;
  }
  snprintf( t_out, t_size, "%s", p );
}

static err_t fail( run_t * t_r, const drv_op_t * t_op, err_t t_code, const char * t_fmt, ... )
  __attribute__( ( format( printf, 4, 5 ) ) );

static err_t fail( run_t * t_r, const drv_op_t * t_op, err_t t_code, const char * t_fmt, ... ) {

  node_err_t * e = t_r->err;
  va_list      ap;
  memset( e, 0, sizeof *e );
  snprintf( e->seq, sizeof e->seq, "%s", kDrvNone == t_r->seq ? "safe" : drvSeqName( t_r->m, t_r->seq ) );
  if ( t_op ) {

    drvOpPath( t_r->m, t_op, e->op, sizeof e->op );
  }
  snprintf( e->code, sizeof e->code, "%s", errName( t_code ) );
  va_start( ap, t_fmt );
  vsnprintf( e->msg, sizeof e->msg, t_fmt, ap );
  va_end( ap );
  return t_code;
}

static uint64_t now( const run_t * t_r ) { return t_r->bus->virtualTime ? t_r->bus->nowUs : i2cbusNowUs(); }

static err_t held( run_t * t_r, const drv_op_t * t_op ) {

  return fail( t_r, t_op, ERR_REFUSED, "held by safety: an actuator only reads until it may move again" );
}

// The hold (proposal §2.5) before a transaction or wait that t_sends or not. A run that starts held (bus.held) only
// reads. A hold that begins while an actuator's run is under way (STOP in the middle of a 2 s init) ends the run at
// once, reads included, so no further byte leaves and the safe bytes need not wait for the rest of the sequence.
// The safe bytes themselves are never held.
static bool refused( const run_t * t_r, bool t_sends ) {

  const drv_bus_t * b = t_r->bus;
  if ( kDrvNone == t_r->seq ) {

    return false;
  }
  return b->held ? t_sends : b->actuator && !b->virtualTime && safetyActuatorsHeld();
}

// On the device an actuator's wait ends early when a hold begins, failing the run as held.
static err_t wait( run_t * t_r, const drv_op_t * t_op, uint32_t t_us ) {

  drv_bus_t * b = t_r->bus;
  if ( b->virtualTime ) {

    b->nowUs += t_us;
    return ERR_OK;
  }
  if ( !b->actuator || b->held ) {

    i2cbusWaitUs( t_us );
    return ERR_OK;
  }
  uint64_t end = i2cbusNowUs() + t_us;
  for ( uint64_t at = i2cbusNowUs(); at < end; at = i2cbusNowUs() ) {

    if ( refused( t_r, false ) ) {

      return held( t_r, t_op );
    }
    i2cbusWaitUs( end - at < kWaitSliceUs ? (uint32_t)( end - at ) : kWaitSliceUs );
  }
  return ERR_OK;
}

static err_t eval( run_t * t_r, const drv_op_t * t_op, uint16_t t_expr, double * t_out ) {

  if ( t_expr >= t_r->m->exprCount ) {

    *t_out = NAN;
    return fail( t_r, t_op, ERR_RANGE, "internal: no expression %u", (unsigned)t_expr );
  }
  const drv_expr_t * e = &t_r->m->exprs[t_expr];
  if ( ERR_OK != exprEval( t_r->m->code + e->off, e->len, &t_r->env, t_out ) ) {

    return fail( t_r, t_op, ERR_RANGE, "an expression read outside a buffer" );
  }
  return ERR_OK;
}

// Fills t_out with the bytes of template t_tpl; returns the byte count (0 on an error, reported).
// A template value as the low 32 bits of its integer part (two's complement, so -1 is FFFFFFFF); NaN and infinity
// give 0. Defined for every double, unlike a cast of a value beyond the integer range.
static uint32_t wire32( double t_v ) {

  if ( !isfinite( t_v ) ) {

    return 0;
  }
  double w = fmod( trunc( t_v ), 4294967296.0 );
  return (uint32_t)( w < 0 ? w + 4294967296.0 : w );
}

static size_t build( run_t * t_r, const drv_op_t * t_op, uint16_t t_tpl, uint8_t * t_out ) {

  if ( t_tpl >= t_r->m->tplCount ) {

    fail( t_r, t_op, ERR_RANGE, "internal: no template %u", (unsigned)t_tpl );
    return 0;
  }
  const drv_tpl_t * tpl = &t_r->m->tpls[t_tpl];
  size_t            n   = 0;
  for ( uint8_t k = 0; k < tpl->count; ++k ) {

    const drv_seg_t * s = &t_r->m->segs[tpl->first + k];
    double            v = 0;
    if ( DRV_SEG_BYTE == s->kind ) {

      t_out[n++] = s->byte;
      continue;
    }
    if ( DRV_SEG_CRC_MODBUS == s->kind ) {

      uint16_t crc = hexCrcModbus( t_out, n );  // over every byte before it, low byte first
      t_out[n++]   = (uint8_t)crc;
      t_out[n++]   = (uint8_t)( crc >> 8 );
      continue;
    }
    if ( ERR_OK != eval( t_r, t_op, s->expr, &v ) ) {

      return 0;
    }
    n += hexEncode( (hex_enc_t)s->enc, wire32( v ), &t_out[n] );
  }
  return n;
}

// While held an I2C write-read may write one byte at most (a register pointer), as code may (cz_i2c_write_read).
static err_t xfer( run_t * t_r, const drv_op_t * t_op, const uint8_t * t_w, size_t t_wn, uint8_t * t_rd, size_t t_rn ) {

  bool     aux  = t_op->at > 0;
  uint8_t  addr = aux ? t_r->m->aux[t_op->at - 1] : t_r->inst->addr;
  if ( refused( t_r, t_wn > ( t_rn ? 1u : 0u ) ) ) {

    return held( t_r, t_op );
  }
  uint64_t t0   = now( t_r );
  err_t    err  = t_r->bus->xfer( t_r->bus, addr, aux, t_w, t_wn, t_rd, t_rn );
  if ( t_r->bus->trace ) {

    t_r->bus->trace( t_r->bus, addr, aux, t_w, t_wn, ERR_OK == err ? t_rd : NULL, t_rn, (uint32_t)( now( t_r ) - t0 ), err );
  }
  if ( ERR_OK == err ) {

    return ERR_OK;
  }
  const char * what = ERR_NACK == err ? "no answer from" : ERR_TIMEOUT == err ? "bus timeout at" : "bus error at";
  return fail( t_r, t_op, err, "%s 0x%02X", what, addr );
}

// One SPI transaction or UART operation, traced and reported like xfer. While held SPI sends no byte of its own: a
// read clocks out zeros only.
static err_t busIo( run_t * t_r, const drv_op_t * t_op, drv_io_t * t_io ) {

  bool sends = DRV_IO_TX == t_io->kind || ( DRV_IO_SPI == t_io->kind && t_io->wn );
  if ( refused( t_r, sends ) ) {

    return held( t_r, t_op );
  }
  uint64_t t0  = now( t_r );
  err_t    err = t_r->bus->io ? t_r->bus->io( t_r->bus, t_io ) : ERR_BUS;
  if ( t_r->bus->traceIo ) {

    t_r->bus->traceIo( t_r->bus, t_io, (uint32_t)( now( t_r ) - t0 ), err );
  }
  if ( ERR_OK == err ) {

    return ERR_OK;
  }
  unsigned ms = (unsigned)( t_io->timeoutUs / 1000 );
  switch ( t_io->kind ) {

    case DRV_IO_RX:
      if ( ERR_TIMEOUT != err ) return fail( t_r, t_op, err, "the J40 UART is not open" );
      if ( t_io->until >= 0 ) return fail( t_r, t_op, err, "no end byte %02X within %u ms (%u bytes came)", (unsigned)t_io->until, ms, (unsigned)t_io->got );
      return fail( t_r, t_op, err, "no answer within %u ms (%u of %u bytes came)", ms, (unsigned)t_io->got, (unsigned)t_io->rn );
    case DRV_IO_SPI: return fail( t_r, t_op, err, "SPI %s", ERR_TIMEOUT == err ? "timeout" : ERR_BAD_ARGS == err ? "settings refused" : "bus error" );
    default: return fail( t_r, t_op, err, "the J40 UART is not open" );
  }
}

// A write, read or write-read transaction: I2C to the op's address, SPI with the op's D/C level.
static err_t transact( run_t * t_r, const drv_op_t * t_op, const uint8_t * t_w, size_t t_wn, uint8_t * t_rd, size_t t_rn ) {

  if ( DRV_BUS_SPI != t_r->m->bus ) {

    return xfer( t_r, t_op, t_w, t_wn, t_rd, t_rn );
  }
  drv_io_t io = { .kind = DRV_IO_SPI, .dc = t_op->dc, .w = t_w, .wn = t_wn, .r = t_rd, .rn = t_rn, .until = -1 };
  return busIo( t_r, t_op, &io );
}

// Stores t_n received bytes in the op's buffer.
static void store( run_t * t_r, const drv_op_t * t_o, const uint8_t * t_src, size_t t_n ) {

  const drv_buf_t * b = &t_r->m->bufs[t_o->buf];
  size_t            n = t_n < b->size ? t_n : b->size;
  memcpy( t_r->inst->bufs + b->offset, t_src, n );
  t_r->inst->bufLens[t_o->buf] = (uint16_t)n;
}

// ---------------------------------------------------------------- ops

static err_t opXfer( run_t * t_r, const drv_op_t * t_o ) {

  uint8_t w[kI2cXferMax], rd[kDrvMaxRead];
  size_t  wn = 0;
  if ( kDrvNone != t_o->tpl && 0 == ( wn = build( t_r, t_o, t_o->tpl, w ) ) ) {

    return ERR_RANGE;
  }
  err_t err = transact( t_r, t_o, w, wn, rd, t_o->rlen );
  if ( ERR_OK == err && t_o->rlen ) {

    store( t_r, t_o, rd, t_o->rlen );
  }
  return err;
}

// SPI full duplex: the bytes clocked in while the template goes out.
static err_t opX( run_t * t_r, const drv_op_t * t_o ) {

  uint8_t  w[kI2cXferMax], rd[kI2cXferMax];
  size_t   wn = build( t_r, t_o, t_o->tpl, w );
  drv_io_t io = { .kind = DRV_IO_SPI, .dc = t_o->dc, .duplex = true, .w = w, .wn = wn, .r = rd, .rn = wn, .until = -1 };
  err_t    err = wn ? busIo( t_r, t_o, &io ) : ERR_RANGE;
  if ( ERR_OK == err ) {

    store( t_r, t_o, rd, wn );
  }
  return err;
}

static err_t opUart( run_t * t_r, const drv_op_t * t_o ) {

  _Static_assert( (int)kUartRxMax >= (int)kI2cXferMax, "a send is built from an I2C-sized template" );
  uint8_t  buf[kUartRxMax];
  drv_io_t io = { .kind = DRV_IO_RX_FLUSH, .dc = -1, .until = -1 };
  if ( DRV_OP_TX == t_o->kind ) {

    io = ( drv_io_t ){ .kind = DRV_IO_TX, .dc = -1, .w = buf, .wn = build( t_r, t_o, t_o->tpl, buf ), .until = -1 };
    if ( 0 == io.wn ) {

      return ERR_RANGE;
    }
  }
  else if ( DRV_OP_RX == t_o->kind ) {

    io = ( drv_io_t ){ .kind = DRV_IO_RX, .dc = -1, .r = buf, .rn = t_o->rlen, .until = t_o->until, .timeoutUs = t_o->us };
  }
  err_t err = busIo( t_r, t_o, &io );
  if ( ERR_OK == err && DRV_OP_RX == t_o->kind ) {

    store( t_r, t_o, buf, io.got );
  }
  return err;
}

static err_t opWrites( run_t * t_r, const drv_op_t * t_o ) {

  for ( uint16_t k = 0; k < t_o->n; ++k ) {

    uint8_t w[kI2cXferMax];
    size_t  wn = build( t_r, t_o, (uint16_t)( t_o->tpl + k ), w );
    err_t   err = wn ? transact( t_r, t_o, w, wn, NULL, 0 ) : ERR_RANGE;
    if ( ERR_OK != err ) {

      return err;
    }
  }
  return ERR_OK;
}

static err_t opSet( run_t * t_r, const drv_op_t * t_o ) {

  for ( uint16_t k = 0; k < t_o->n; ++k ) {

    const drv_set_t * s = &t_r->m->sets[t_o->expr + k];
    double            v = NAN;
    if ( ERR_OK != eval( t_r, t_o, s->expr, &v ) ) {

      return ERR_RANGE;
    }
    t_r->inst->nums[s->slot] = v;
  }
  return ERR_OK;
}

// Sends t_n framebuffer bytes from t_src in chunks: on I2C each preceded by the prefix template, on SPI with D/C high.
static err_t sendChunks( run_t * t_r, const drv_op_t * t_o, const uint8_t * t_src, size_t t_n ) {

  if ( DRV_BUS_SPI == t_r->m->bus ) {

    size_t chunk = t_o->n ? t_o->n : t_n;
    for ( size_t off = 0; off < t_n; off += chunk ) {

      drv_io_t io = { .kind = DRV_IO_SPI, .dc = 1, .w = t_src + off, .wn = t_n - off < chunk ? t_n - off : chunk, .until = -1 };
      err_t    err = busIo( t_r, t_o, &io );
      if ( ERR_OK != err ) {

        return err;
      }
    }
    return ERR_OK;
  }
  uint8_t w[kI2cXferMax];
  size_t  prefix = build( t_r, t_o, t_o->tpl2, w );
  if ( 0 == prefix ) {

    return ERR_RANGE;  // reported by build: never send pixel data without its prefix
  }
  for ( size_t off = 0; off < t_n; off += t_o->n ) {

    size_t len = t_n - off < t_o->n ? t_n - off : t_o->n;
    memcpy( w + prefix, t_src + off, len );
    err_t err = xfer( t_r, t_o, w, prefix + len, NULL, 0 );
    if ( ERR_OK != err ) {

      return err;
    }
  }
  return ERR_OK;
}

// Layout rgb565: the monochrome framebuffer row by row, two bytes per pixel (big endian), D/C high.
static err_t sendRgb565( run_t * t_r, const drv_op_t * t_o ) {

  const drv_display_t * d = &t_r->m->display;
  uint8_t               row[2 * 256];
  for ( unsigned y = 0; y < d->height; ++y ) {

    const uint8_t * page = t_r->inst->fb + (size_t)( y / 8u ) * d->width;
    for ( unsigned x = 0; x < d->width; ++x ) {

      uint16_t c     = ( page[x] >> ( y % 8u ) ) & 1u ? d->fg565 : d->bg565;
      row[2 * x]     = (uint8_t)( c >> 8 );
      row[2 * x + 1] = (uint8_t)c;
    }
    drv_io_t io  = { .kind = DRV_IO_SPI, .dc = 1, .w = row, .wn = 2u * d->width, .until = -1 };
    err_t    err = busIo( t_r, t_o, &io );
    if ( ERR_OK != err ) {

      return err;
    }
  }
  return ERR_OK;
}

static err_t opFb( run_t * t_r, const drv_op_t * t_o ) {

  const drv_display_t * d = &t_r->m->display;
  if ( !t_r->inst->fb ) {

    return fail( t_r, t_o, ERR_RANGE, "no framebuffer" );
  }
  if ( DRV_OP_FB == t_o->kind ) {

    return DRV_LAYOUT_RGB565 == d->layout ? sendRgb565( t_r, t_o )
                                          : sendChunks( t_r, t_o, t_r->inst->fb, (size_t)d->width * ( d->height / 8u ) );
  }
  for ( unsigned page = 0; page < d->height / 8u; ++page ) {

    uint8_t w[kI2cXferMax];
    t_r->inst->nums[t_o->slot] = page;
    size_t wn                  = build( t_r, t_o, t_o->tpl, w );
    err_t  err                 = wn ? transact( t_r, t_o, w, wn, NULL, 0 ) : ERR_RANGE;
    if ( ERR_OK == err ) {

      err = sendChunks( t_r, t_o, t_r->inst->fb + (size_t)page * d->width, d->width );
    }
    if ( ERR_OK != err ) {

      return err;
    }
  }
  return ERR_OK;
}

// ---------------------------------------------------------------- frames

static err_t push( run_t * t_r, const drv_op_t * t_o, drv_block_t t_blk ) {

  if ( t_r->sp > kDrvMaxDepth ) {

    return fail( t_r, t_o, ERR_BUDGET, "ops nested too deep" );
  }
  t_r->frames[t_r->sp++] = ( frame_t ){ .blk = t_blk, .op = t_o ? (uint16_t)( t_o - t_r->m->ops ) : kDrvNone,
                                        .startUs = now( t_r ) };
  return ERR_OK;
}

static err_t opBranch( run_t * t_r, const drv_op_t * t_o ) {

  double c = 0;
  err_t  err;
  switch ( t_o->kind ) {

    case DRV_OP_CHECK:
      if ( ERR_OK != ( err = eval( t_r, t_o, t_o->expr, &c ) ) || exprTruthy( c ) ) return err;
      return fail( t_r, t_o, ERR_CHECK, "%s", kDrvNone != t_o->msg ? drvStr( t_r->m, t_o->msg ) : "check failed" );
    case DRV_OP_IF:
      if ( ERR_OK != ( err = eval( t_r, t_o, t_o->expr, &c ) ) ) return err;
      return ( exprTruthy( c ) ? t_o->a : t_o->b ).count ? push( t_r, t_o, exprTruthy( c ) ? t_o->a : t_o->b ) : ERR_OK;
    case DRV_OP_REPEAT:
      if ( 0xFF != t_o->slot ) t_r->inst->nums[t_o->slot] = 0;
      return push( t_r, t_o, t_o->a );
    case DRV_OP_CALL: return push( t_r, t_o, t_r->m->seqs[t_o->n] );
    default: return push( t_r, t_o, t_o->a );  // until
  }
}

static err_t step( run_t * t_r, const drv_op_t * t_o ) {

  switch ( t_o->kind ) {

    case DRV_OP_XFER: return opXfer( t_r, t_o );
    case DRV_OP_WRITES: return opWrites( t_r, t_o );
    case DRV_OP_WAIT: return wait( t_r, t_o, t_o->us );
    case DRV_OP_SET: return opSet( t_r, t_o );
    case DRV_OP_FB:
    case DRV_OP_FB_PAGES: return opFb( t_r, t_o );
    case DRV_OP_X: return opX( t_r, t_o );
    case DRV_OP_TX:
    case DRV_OP_RX:
    case DRV_OP_RX_FLUSH: return opUart( t_r, t_o );
    default: return opBranch( t_r, t_o );
  }
}

// A frame's block ran to its end: loop (repeat, until) or pop.
static err_t endFrame( run_t * t_r, frame_t * t_f ) {

  const drv_op_t * o = kDrvNone != t_f->op ? &t_r->m->ops[t_f->op] : NULL;
  double           c = 0;
  if ( o && DRV_OP_REPEAT == o->kind && ++t_f->iter < o->n ) {

    if ( 0xFF != o->slot ) t_r->inst->nums[o->slot] = t_f->iter;
    t_f->pc = 0;
    return ERR_OK;
  }
  if ( o && DRV_OP_UNTIL == o->kind ) {

    err_t err = eval( t_r, o, o->expr, &c );
    if ( ERR_OK != err || exprTruthy( c ) ) {

      t_r->sp -= ERR_OK == err;
      return err;
    }
    if ( now( t_r ) - t_f->startUs >= o->us ) {

      return fail( t_r, o, ERR_TIMEOUT, "condition not met within %u ms", (unsigned)( o->us / 1000 ) );
    }
    t_f->pc = 0;
    return wait( t_r, o, o->everyUs );
  }
  t_r->sp--;
  return ERR_OK;
}

static err_t loop( run_t * t_r ) {

  while ( t_r->sp > 0 ) {

    frame_t * f = &t_r->frames[t_r->sp - 1];
    if ( ++t_r->ops > kDrvMaxRunOps ) {

      return fail( t_r, kDrvNone != f->op ? &t_r->m->ops[f->op] : NULL, ERR_BUDGET, "more than %d ops in one run",
                   kDrvMaxRunOps );
    }
    err_t err = f->pc >= f->blk.count ? endFrame( t_r, f ) : step( t_r, &t_r->m->ops[f->blk.first + f->pc++] );
    if ( ERR_OK != err ) {

      return err;
    }
  }
  return ERR_OK;
}

// ---------------------------------------------------------------- entry points

err_t drvExecSafe( const drv_inst_t * t_inst, drv_bus_t * t_bus, node_err_t * t_err ) {

  const drv_model_t * m = t_inst->m;
  run_t               r = { .inst = t_inst, .m = m, .bus = t_bus, .err = t_err, .seq = kDrvNone };
  r.env                 = ( expr_env_t ){ .nums = t_inst->nums, .bufs = r.bufPtrs, .bufLens = t_inst->bufLens };
  err_t first           = ERR_OK;
  int8_t dc             = DRV_BUS_SPI == m->bus && m->spi.dc ? 0 : -1;  // commands, as the compiler describes them
  for ( uint8_t k = 0; k < m->safeCount; ++k ) {

    _Static_assert( (int)kUartRxMax >= (int)kI2cXferMax, "a send is built from an I2C-sized template" );
    uint8_t  w[kI2cXferMax];
    drv_op_t op  = { .kind = DRV_OP_TX, .dc = dc, .tpl = m->safeTpl[k], .path = m->safePath[k], .msg = kDrvNone };
    size_t   wn  = build( &r, &op, op.tpl, w );
    drv_io_t io  = { .kind = DRV_IO_TX, .dc = -1, .w = w, .wn = wn, .until = -1 };
    err_t    err = 0 == wn                     ? ERR_RANGE
                   : DRV_BUS_UART == m->bus    ? busIo( &r, &op, &io )
                                               : transact( &r, &op, w, wn, NULL, 0 );
    first = ERR_OK == first ? err : first;  // every template is tried: hold as much as answers
  }
  return first;
}

static err_t busI2cXfer( drv_bus_t * t_bus, uint8_t t_addr, bool t_aux, const uint8_t * t_w, size_t t_wn, uint8_t * t_r,
                         size_t t_rn ) {

  (void)t_aux;
  return i2cbusXfer( t_bus->muxCh, t_addr, t_w, t_wn, t_r, t_rn );
}

void drvBusI2c( drv_bus_t * t_bus, int t_muxCh ) {

  memset( t_bus, 0, sizeof *t_bus );
  t_bus->xfer  = busI2cXfer;
  t_bus->muxCh = t_muxCh;
}

// SPI: a write-read is one transaction, the read clocking out zeros after the written bytes.
static err_t busSpi( drv_bus_t * t_bus, drv_io_t * t_io ) {

  spibus_dev_t dev = { .hz = t_bus->spiHz, .mode = t_bus->spiMode, .cs = t_bus->spiCs, .dc = t_io->dc };
  if ( t_io->duplex || !t_io->rn ) {

    return spibusXfer( &dev, t_io->w, t_io->duplex ? t_io->r : NULL, t_io->wn );
  }
  uint8_t tx[kI2cXferMax + kDrvMaxRead] = { 0 }, rx[kI2cXferMax + kDrvMaxRead];
  if ( t_io->wn + t_io->rn > sizeof tx ) {

    return ERR_BAD_ARGS;
  }
  if ( t_io->wn ) {

    memcpy( tx, t_io->w, t_io->wn );
  }
  err_t err = spibusXfer( &dev, tx, rx, t_io->wn + t_io->rn );
  if ( ERR_OK == err ) {

    memcpy( t_io->r, rx + t_io->wn, t_io->rn );
  }
  return err;
}

static err_t busUart( drv_bus_t * t_bus, drv_io_t * t_io ) {

  (void)t_bus;
  switch ( t_io->kind ) {

    case DRV_IO_TX: return uartportWrite( t_io->w, t_io->wn );
    case DRV_IO_RX: return uartportRead( t_io->r, t_io->rn, t_io->until, t_io->timeoutUs, &t_io->got );
    case DRV_IO_RX_FLUSH: uartportFlush(); return uartportIsOpen() ? ERR_OK : ERR_BUS;
    default: return ERR_BAD_ARGS;
  }
}

void drvBusFor( drv_bus_t * t_bus, const drv_model_t * t_m, int t_muxCh, uint8_t t_cs ) {

  drvBusI2c( t_bus, t_muxCh );
  t_bus->actuator = t_m->actuator;
  if ( DRV_BUS_SPI == t_m->bus ) {

    t_bus->xfer    = NULL;
    t_bus->io      = busSpi;
    t_bus->spiHz   = t_m->spi.hz;
    t_bus->spiMode = t_m->spi.mode;
    t_bus->spiCs   = t_m->spi.dc ? SPIBUS_CS_IO10 : t_cs;
  }
  else if ( DRV_BUS_UART == t_m->bus ) {

    t_bus->xfer = NULL;
    t_bus->io   = busUart;
  }
}

err_t drvUartOpen( const drv_model_t * t_m ) {

  if ( DRV_BUS_UART != t_m->bus ) {

    return ERR_OK;
  }
  uartport_cfg_t c = { .baud     = t_m->uart.baud,
                       .dataBits = t_m->uart.dataBits,
                       .parity   = t_m->uart.parity,
                       .stopBits = t_m->uart.stopBits,
                       .rs485    = t_m->uart.rs485 };
  return uartportOpen( &c );
}

void drvInstReset( const drv_inst_t * t_inst ) {

  const drv_model_t * m = t_inst->m;
  for ( uint8_t k = 0; k < m->inCount; ++k ) {

    t_inst->nums[m->inBase + k] = m->inputs[k].def;
  }
  for ( uint8_t k = 0; k < m->outCount; ++k ) {

    t_inst->nums[m->outBase + k] = NAN;
  }
  for ( uint8_t k = 0; k < m->varCount; ++k ) {

    t_inst->nums[m->varBase + k] = m->varInit[k];
  }
  memset( t_inst->bufLens, 0, m->bufCount * sizeof *t_inst->bufLens );
}

err_t drvExecRun( const drv_inst_t * t_inst, uint16_t t_seq, drv_bus_t * t_bus, node_err_t * t_err ) {

  const drv_model_t * m = t_inst->m;
  if ( t_seq >= DRV_SEQ_NAMED + m->namedCount || !m->hasSeq[t_seq] ) {

    return ERR_OK;
  }
  run_t r = { .inst = t_inst, .m = m, .bus = t_bus, .err = t_err, .seq = t_seq };
  for ( uint8_t k = 0; k < m->bufCount; ++k ) {

    r.bufPtrs[k] = t_inst->bufs + m->bufs[k].offset;
  }
  r.env = ( expr_env_t ){ .nums = t_inst->nums, .bufs = r.bufPtrs, .bufLens = t_inst->bufLens };
  for ( uint8_t k = m->localBase; k < m->slotCount; ++k ) {

    t_inst->nums[k] = NAN;
  }
  push( &r, NULL, m->seqs[t_seq] );
  return loop( &r );
}
