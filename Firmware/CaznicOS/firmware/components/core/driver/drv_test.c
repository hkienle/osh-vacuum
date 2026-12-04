// drv_test.c – drv.test: a bench instance on the real bus (drvBusI2c) with a trace hook that records every transaction
// of the phases detect, init, write and poll, and an actuator's safe bytes at the end. Code packages run the same
// phases with their functions in one drv_work job (M23 contract §2.8). A hold that begins during the test (STOP, link
// lost) ends an actuator's run at its next op (drvBusFor watches it) and its polls, and skips deinit: only the safe
// bytes follow.
#include "driver/drv_test.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "base/hexbytes.h"
#include "base/mem.h"
#include "driver/drv_bench.h"
#include "driver/drv_codevec.h"
#include "driver/drv_coderun.h"
#include "driver/drv_exec.h"
#include "driver/drv_work.h"
#include "base/value.h"
#include "services/i2cbus.h"
#include "services/safety.h"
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

// {ok, err?} of one sequence run or code call.
static cJSON * seqResult( err_t t_err, const node_err_t * t_ne, bool * t_ok ) {

  cJSON * res = cJSON_CreateObject();
  cJSON_AddBoolToObject( res, "ok", ERR_OK == t_err );
  if ( ERR_OK != t_err ) {

    cJSON * e = cJSON_AddObjectToObject( res, "err" );
    cJSON_AddStringToObject( e, "seq", t_ne->seq );
    cJSON_AddStringToObject( e, "op", t_ne->op );
    cJSON_AddStringToObject( e, "code", t_ne->code );
    cJSON_AddStringToObject( e, "msg", t_ne->msg );
  }
  *t_ok = ERR_OK == t_err;
  return res;
}

static cJSON * runSeq( drv_bench_t * t_b, uint16_t t_seq, drv_bus_t * t_bus, trace_t * t_t, const char * t_phase,
                       bool * t_ok ) {

  node_err_t ne;
  t_t->phase = t_phase;
  err_t err  = drvExecRun( &t_b->inst, t_seq, t_bus, &ne );
  return seqResult( err, &ne, t_ok );
}

static bool actuatorHeld( const drv_model_t * t_m ) { return t_m->actuator && safetyActuatorsHeld(); }

static void runPolls( drv_bench_t * t_b, const drv_test_args_t * t_args, drv_bus_t * t_bus, trace_t * t_t, cJSON * t_r ) {

  cJSON *  polls = cJSON_AddArrayToObject( t_r, "polls" );
  uint32_t gapMs = t_b->m->pollEveryMs < kDrvTestGapMaxMs ? t_b->m->pollEveryMs : kDrvTestGapMaxMs;
  for ( int k = 0; k < t_args->polls && !actuatorHeld( t_b->m ); ++k ) {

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

// ---------------------------------------------------------------- code packages

enum { kCodeTestLogMax = 16 };

typedef struct {
  drv_job_t               job;
  const drv_model_t *     m;
  const drv_test_args_t * a;
  drv_bench_t *           b;
  code_run_t *            r;
  trace_t *               t;
  cJSON *                 res;
  cJSON *                 log;
  uint32_t                logLost;  // lines beyond kCodeTestLogMax
  code_use_t              use[VM_FN_COUNT];
  bool                    ran[VM_FN_COUNT];
} code_test_t;

static void codeLog( code_run_t * t_r, const char * t_line ) {

  code_test_t * c = t_r->logCtx;
  if ( cJSON_GetArraySize( c->log ) < kCodeTestLogMax ) {

    cJSON_AddItemToArray( c->log, cJSON_CreateString( t_line ) );
  }
  else {

    c->logLost++;
  }
}

static cJSON * codeOutputs( const code_test_t * t_c ) {

  cJSON * out = cJSON_CreateObject();
  for ( uint8_t k = 0; k < t_c->m->outCount; ++k ) {

    const char *       id = t_c->m->outputs[k].id;
    const code_out_t * o  = &t_c->r->out[k];
    uint8_t            ty = t_c->r->outType[k];
    char               rgb[8];
    if ( !o->valid ) cJSON_AddNullToObject( out, id );
    else if ( VAL_BOOL == ty ) cJSON_AddBoolToObject( out, id, 0 != o->num );
    else if ( VAL_TEXT == ty ) cJSON_AddStringToObject( out, id, t_c->r->outText[k] );
    else if ( VAL_COLOR == ty ) {

      valueColorFormat( o->bits & 0xFFFFFFu, rgb );
      cJSON_AddStringToObject( out, id, rgb );
    }
    else cJSON_AddNumberToObject( out, id, isfinite( o->num ) ? o->num : 0 );
  }
  return out;
}

// Calls t_fn in phase t_phase; its {ok, err?} (the declarative shape).
static cJSON * codeCall( code_test_t * t_c, vm_fn_t t_fn, const char * t_phase, bool * t_ok ) {

  vm_result_t  res;
  node_err_t   ne = { 0 };
  code_use_t * u  = &t_c->use[t_fn];
  t_c->t->phase   = t_phase;
  codeRunCall( t_c->r, t_fn, &res );
  u->insns        = res.insns > u->insns ? res.insns : u->insns;
  u->hostUs       = res.hostUs > u->hostUs ? res.hostUs : u->hostUs;
  t_c->ran[t_fn]  = true;
  return seqResult( codeRunResult( t_fn, &res, &ne ), &ne, t_ok );
}

static void codePolls( code_test_t * t_c ) {

  cJSON *  polls = cJSON_AddArrayToObject( t_c->res, "polls" );
  uint32_t gapMs = t_c->m->periodMs < kDrvTestGapMaxMs ? t_c->m->periodMs : kDrvTestGapMaxMs;
  // A trapped instance runs nothing more; an actuator held by safety meanwhile (STOP, link lost) goes on to its safe
  // bytes at once (its sends would be refused anyway).
  for ( int k = 0; k < t_c->a->polls && t_c->r->alive && !actuatorHeld( t_c->m ); ++k ) {

    bool     ok;
    uint64_t t0  = i2cbusNowUs();
    t_c->t->poll = k;
    cJSON * one  = codeCall( t_c, VM_FN_POLL, "poll", &ok );
    cJSON_AddNumberToObject( one, "ms", (double)( i2cbusNowUs() - t0 ) / 1000.0 );
    cJSON_AddItemToObject( one, "outputs", codeOutputs( t_c ) );
    cJSON_AddItemToArray( polls, one );
    if ( k + 1 < t_c->a->polls && gapMs ) {

      i2cbusWaitUs( gapMs * 1000u );
    }
  }
  t_c->t->poll = -1;
}

// detect (if exported), init, write (if exported), the polls, then drv_stop untraced.
static void codePhases( code_test_t * t_c ) {

  code_run_t * r  = t_c->r;
  bool         ok = true;
  if ( codeRunHas( r, VM_FN_DETECT ) ) cJSON_AddItemToObject( t_c->res, "detect", codeCall( t_c, VM_FN_DETECT, "detect", &ok ) );
  else cJSON_AddNullToObject( t_c->res, "detect" );
  if ( r->alive ) cJSON_AddItemToObject( t_c->res, "init", codeCall( t_c, VM_FN_INIT, "init", &ok ) );
  else cJSON_AddItemToObject( t_c->res, "init", cJSON_Duplicate( cJSON_GetObjectItem( t_c->res, "detect" ), true ) );  // drv_detect stopped it: init could not run, for the same reason
  if ( ok && r->alive && codeRunHas( r, VM_FN_WRITE ) ) {

    cJSON_AddItemToObject( t_c->res, "write", codeCall( t_c, VM_FN_WRITE, "write", &ok ) );
  }
  if ( ok ) codePolls( t_c );
  else cJSON_AddArrayToObject( t_c->res, "polls" );
  drv_bus_t traced = r->real;
  r->real.trace     = NULL;  // drv_stop is not traced, as deinit
  r->real.traceIo   = NULL;
  if ( r->alive && codeRunHas( r, VM_FN_STOP ) ) {

    cJSON_Delete( codeCall( t_c, VM_FN_STOP, "stop", &ok ) );
  }
  r->real = traced;
}

// The job: everything that touches the instance runs here (the drvvm task on the device), the link task waits.
static void codeJob( drv_job_t * t_job ) {

  code_test_t * c = t_job->ctx;
  code_run_t *  r = c->r;
  vm_result_t   res;
  r->store = kvstoreOpenScratch();  // a trial run leaves the package's own store alone
  if ( VM_OK == codeRunOpen( r, c->a->wasm, c->a->wasmLen, &res ) ) {

    codePhases( c );
  }
  else {

    node_err_t ne  = { 0 };
    bool       ok  = false;
    err_t      err = codeRunResult( VM_FN_INIT, &res, &ne );
    strCopy( ne.op, sizeof ne.op, "load" );
    cJSON_AddNullToObject( c->res, "detect" );
    cJSON_AddItemToObject( c->res, "init", seqResult( err, &ne, &ok ) );
    cJSON_AddArrayToObject( c->res, "polls" );
  }
  if ( c->m->actuator ) {  // it ends held: the host safe bytes, then drv_safe (traced, phase safe)

    drv_bus_t bus;
    drvBusFor( &bus, c->m, c->a->muxCh, c->a->cs );
    bus.trace    = r->real.trace;
    bus.traceIo  = r->real.traceIo;
    bus.traceCtx = c->t;
    c->t->phase  = "safe";
    drvExecSafe( &c->b->inst, &bus, &( node_err_t ){ 0 } );
    if ( r->alive && codeRunHas( r, VM_FN_SAFE ) ) {

      bool ok;
      cJSON_Delete( codeCall( c, VM_FN_SAFE, "safe", &ok ) );
    }
  }
  codeRunClose( r );
  kvstoreClose( r->store );
  r->store = NULL;
}

static void codeResult( const code_test_t * t_c ) {

  cJSON * code = cJSON_AddObjectToObject( t_c->res, "code" );
  cJSON * use  = cJSON_CreateObject();
  cJSON_AddStringToObject( code, "backend", DRV_CODE_NATIVE == t_c->r->backend ? "native" : "wasm" );
  for ( int fn = 0; fn < VM_FN_COUNT; ++fn ) {

    if ( t_c->ran[fn] ) {

      cJSON * one = cJSON_AddObjectToObject( use, vmFnName( (vm_fn_t)fn ) );
      cJSON_AddNumberToObject( one, "insns", t_c->use[fn].insns );
      cJSON_AddNumberToObject( one, "host_ms", t_c->use[fn].hostUs / 1000.0 );
    }
  }
  cJSON_AddItemToObject( code, "use", use );
  cJSON_AddItemToObject( code, "log", t_c->log );
  cJSON_AddNumberToObject( code, "log_dropped", (double)( t_c->r->logDropped + t_c->logLost ) );
}

static err_t codeTest( drv_bench_t * t_b, const drv_test_args_t * t_a, trace_t * t_t, cJSON * t_r ) {

  code_test_t c = { .m = t_b->m, .a = t_a, .b = t_b, .t = t_t, .res = t_r };
  c.r           = memCalloc( sizeof *c.r, MEM_BIG );
  if ( !c.r ) {

    return ERR_NO_MEMORY;
  }
  c.log = cJSON_CreateArray();
  codeRunSetup( c.r, c.m, t_a->addr, (int8_t)t_a->muxCh, t_a->cs );
  c.r->backend = drvCodeVecBackend( c.m, t_a->backend );
  codeRunParams( c.r, t_b->params->v );
  for ( uint8_t k = 0; k < c.m->inCount; ++k ) {

    c.r->in[k] = codeRunIn( (float)t_b->inst.nums[c.m->inBase + k], true );
  }
  c.r->logSink       = codeLog;
  c.r->logCtx        = &c;
  c.r->real.trace    = t_a->trace ? traceHook : NULL;
  c.r->real.traceIo  = t_a->trace ? traceIoHook : NULL;
  c.r->real.traceCtx = t_t;
  c.job              = ( drv_job_t ){ .fn = codeJob, .ctx = &c };
  drvWorkRun( &c.job );
  codeResult( &c );
  memFree( c.r );
  return ERR_OK;
}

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
  if ( ERR_OK == err && t_m->isCode ) {

    err = codeTest( &b, t_args, &t, t_r );
    cJSON_AddItemToObject( t_r, "trace", t.list );
    t.list = NULL;
  }
  else if ( ERR_OK == err ) {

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
    if ( !actuatorHeld( t_m ) ) {

      drvExecRun( &b.inst, DRV_SEQ_DEINIT, &bus, &(node_err_t){ 0 } );
    }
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
