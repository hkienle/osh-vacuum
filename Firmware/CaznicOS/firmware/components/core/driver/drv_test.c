// drv_test.c – drv.test: a bench instance on the real bus (drvBusI2c) with a trace hook that records every transaction
// of the phases detect, init, write and poll, and an actuator's safe bytes at the end.
#include "driver/drv_test.h"

#include <stdio.h>
#include <string.h>

#include "base/hexbytes.h"
#include "driver/drv_bench.h"
#include "driver/drv_exec.h"
#include "services/i2cbus.h"
#include "services/uartport.h"

typedef struct {
  cJSON *      list;
  int          count;
  const char * phase;
  int          poll;  // -1 outside the poll phase
} trace_t;

static void traceHex( cJSON * t_e, const char * t_key, const uint8_t * t_b, size_t t_n ) {

  char hex[3 * kI2cXferMax + 1];
  hexFormat( t_b, t_n < kI2cXferMax ? t_n : kI2cXferMax, hex, sizeof hex );
  cJSON_AddStringToObject( t_e, t_key, hex );
  if ( t_n > kI2cXferMax && !cJSON_GetObjectItemCaseSensitive( t_e, "bytes" ) ) {

    cJSON_AddNumberToObject( t_e, "bytes", (double)t_n );
  }
}

// A new trace entry of the current phase, NULL when the trace is full.
static cJSON * traceEntry( trace_t * t_t ) {

  if ( t_t->count >= kDrvTestTraceMax ) {

    return NULL;
  }
  cJSON * e = cJSON_CreateObject();
  cJSON_AddStringToObject( e, "phase", t_t->phase );
  if ( t_t->poll >= 0 ) {

    cJSON_AddNumberToObject( e, "poll", t_t->poll );
  }
  return e;
}

static void traceDone( trace_t * t_t, cJSON * t_e, uint32_t t_us, err_t t_err ) {

  cJSON_AddNumberToObject( t_e, "ms", t_us / 1000.0 );
  if ( ERR_OK != t_err ) {

    cJSON_AddStringToObject( t_e, "err", errName( t_err ) );
  }
  cJSON_AddItemToArray( t_t->list, t_e );
  t_t->count++;
}

static void traceIoHook( drv_bus_t * t_bus, const drv_io_t * t_io, uint32_t t_us, err_t t_err ) {

  trace_t * t = t_bus->traceCtx;
  cJSON *   e = traceEntry( t );
  bool      ok = ERR_OK == t_err;
  if ( !e ) {

    return;
  }
  switch ( t_io->kind ) {

    case DRV_IO_SPI:
      if ( t_io->dc >= 0 ) cJSON_AddNumberToObject( e, "dc", t_io->dc );
      traceHex( e, t_io->duplex ? "x" : "w", t_io->w, t_io->wn );
      if ( t_io->rn && ok ) traceHex( e, "r", t_io->r, t_io->rn );
      break;
    case DRV_IO_TX: traceHex( e, "tx", t_io->w, t_io->wn ); break;
    case DRV_IO_RX: traceHex( e, "rx", t_io->r, t_io->got ); break;
    default: cJSON_AddBoolToObject( e, "flush", true ); break;
  }
  traceDone( t, e, t_us, t_err );
}

static void traceHook( drv_bus_t * t_bus, uint8_t t_addr, bool t_aux, const uint8_t * t_w, size_t t_wn,
                       const uint8_t * t_r, size_t t_rn, uint32_t t_us, err_t t_err ) {

  trace_t * t = t_bus->traceCtx;
  char      at[8];
  cJSON *   e = traceEntry( t );
  if ( !e ) {

    return;
  }
  if ( t_aux ) {

    snprintf( at, sizeof at, "0x%02X", t_addr );
    cJSON_AddStringToObject( e, "at", at );
  }
  if ( t_wn || !t_rn ) {

    traceHex( e, "w", t_w, t_wn );
  }
  if ( t_rn && t_r ) {

    traceHex( e, "r", t_r, t_rn );
  }
  traceDone( t, e, t_us, t_err );
}

// {ok, err?} of one sequence run.
static cJSON * runSeq( drv_bench_t * t_b, uint16_t t_seq, drv_bus_t * t_bus, trace_t * t_t, const char * t_phase,
                       bool * t_ok ) {

  node_err_t ne;
  t_t->phase  = t_phase;
  err_t   err = drvExecRun( &t_b->inst, t_seq, t_bus, &ne );
  cJSON * res = cJSON_CreateObject();
  cJSON_AddBoolToObject( res, "ok", ERR_OK == err );
  if ( ERR_OK != err ) {

    cJSON * e = cJSON_AddObjectToObject( res, "err" );
    cJSON_AddStringToObject( e, "seq", ne.seq );
    cJSON_AddStringToObject( e, "op", ne.op );
    cJSON_AddStringToObject( e, "code", ne.code );
    cJSON_AddStringToObject( e, "msg", ne.msg );
  }
  *t_ok = ERR_OK == err;
  return res;
}

static void runPolls( drv_bench_t * t_b, const drv_test_args_t * t_args, drv_bus_t * t_bus, trace_t * t_t, cJSON * t_r ) {

  cJSON *  polls = cJSON_AddArrayToObject( t_r, "polls" );
  uint32_t gapMs = t_b->m->pollEveryMs < kDrvTestGapMaxMs ? t_b->m->pollEveryMs : kDrvTestGapMaxMs;
  for ( int k = 0; k < t_args->polls; ++k ) {

    bool     ok;
    uint64_t t0 = i2cbusNowUs();
    t_t->poll   = k;
    cJSON * one = runSeq( t_b, DRV_SEQ_POLL, t_bus, t_t, "poll", &ok );
    cJSON_AddNumberToObject( one, "ms", (double)( i2cbusNowUs() - t0 ) / 1000.0 );
    cJSON_AddItemToObject( one, "outputs", drvBenchOutputs( t_b ) );
    cJSON_AddItemToArray( polls, one );
    if ( k + 1 < t_args->polls && gapMs ) {

      i2cbusWaitUs( gapMs * 1000u );
    }
  }
  t_t->poll = -1;
}

// Input defaults as a node starts with them, then the given values.
static bool applyInputs( drv_bench_t * t_b, const cJSON * t_values, char * t_msg, size_t t_size ) {

  for ( uint8_t k = 0; k < t_b->m->inCount; ++k ) {

    t_b->inst.nums[t_b->m->inBase + k] = t_b->m->inputs[k].def;
  }
  return drvBenchInputs( t_b, t_values, t_msg, t_size );
}

err_t drvTestRun( const drv_model_t * t_m, const drv_test_args_t * t_args, cJSON * t_r, char * t_msg, size_t t_size ) {

  drv_bench_t b;
  drv_bus_t   bus;
  trace_t     t  = { .list = cJSON_CreateArray(), .poll = -1 };
  bool        ok = false;
  err_t       err = drvBenchOpen( &b, t_m ) ? ERR_OK : ERR_NO_MEMORY;
  if ( ERR_OK == err ) {

    drvInstReset( &b.inst );
    b.inst.addr = t_args->addr;
    err = drvBenchParams( &b, t_args->params, t_msg, t_size ) && applyInputs( &b, t_args->inputs, t_msg, t_size )
              ? ERR_OK : ERR_BAD_ARGS;
  }
  bool wasOpen = uartportIsOpen();
  if ( ERR_OK == err && ERR_OK != drvUartOpen( t_m ) ) {

    snprintf( t_msg, t_size, "the J40 UART could not be opened" );
    err = ERR_BUS;
  }
  if ( ERR_OK == err ) {

    drvBusFor( &bus, t_m, t_args->muxCh, t_args->cs );
    bus.trace    = t_args->trace ? traceHook : NULL;
    bus.traceIo  = t_args->trace ? traceIoHook : NULL;
    bus.traceCtx = &t;
    if ( t_m->hasSeq[DRV_SEQ_DETECT] ) cJSON_AddItemToObject( t_r, "detect", runSeq( &b, DRV_SEQ_DETECT, &bus, &t, "detect", &ok ) );
    else cJSON_AddNullToObject( t_r, "detect" );
    cJSON_AddItemToObject( t_r, "init", runSeq( &b, DRV_SEQ_INIT, &bus, &t, "init", &ok ) );
    if ( ok && t_m->hasSeq[DRV_SEQ_WRITE] && !t_m->isDisplay ) {

      cJSON_AddItemToObject( t_r, "write", runSeq( &b, DRV_SEQ_WRITE, &bus, &t, "write", &ok ) );
    }
    if ( ok ) runPolls( &b, t_args, &bus, &t, t_r );
    else cJSON_AddArrayToObject( t_r, "polls" );
    bus.trace   = NULL;
    bus.traceIo = NULL;
    drvExecRun( &b.inst, DRV_SEQ_DEINIT, &bus, &(node_err_t){ 0 } );
    if ( t_m->actuator ) {  // an actuator ends held, as the scheduler leaves it (proposal §2.5); traced

      bus.trace   = t_args->trace ? traceHook : NULL;
      bus.traceIo = t_args->trace ? traceIoHook : NULL;
      t.phase     = "safe";
      drvExecSafe( &b.inst, &bus, &(node_err_t){ 0 } );
    }
    cJSON_AddItemToObject( t_r, "trace", t.list );
    t.list = NULL;
  }
  if ( !wasOpen && DRV_BUS_UART == t_m->bus ) {

    uartportClose();
  }
  cJSON_Delete( t.list );
  drvBenchClose( &b );
  return err;
}
