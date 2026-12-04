// drv_code.c – Code package node adapter (M23 contract §2.10). The control task captures inputs and shows outputs the
// io task published, as drv_node does. The io task's hooks copy inputs and parameters into the node's pool entry,
// post a job and return ERR_PENDING until it is done (inline mode: at once); then they publish its outputs and
// result. Hold and stop never wait: the host's safe bytes go out from the io task, drv_safe and drv_stop are queued.
// The pool is allocated once (boot or the first graph build), never in the io task.
#include "driver/drv_code.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "base/log.h"
#include "base/mem.h"
#include "driver/drv_coderun.h"
#include "driver/drv_exec.h"
#include "driver/drv_work.h"
#include "graph/catalog.h"
#include "graph/iosched.h"
#include "graph/runtime.h"
#include "services/i2cbus.h"
#include "services/spibus.h"
#include "services/uartport.h"

enum {
  kStatSecs = 10,                             // graph.status: maxima over the last 10 s, one bucket per second
  kSafeNums = kDrvMaxParams + kDrvMaxPorts,   // number slots of a package: parameters, inputs, outputs
};

typedef enum { JOB_START = 0, JOB_POLL, JOB_WRITE } job_kind_t;

typedef struct {
  uint32_t sec;  // bus clock in seconds of the bucket
  uint32_t insns;
  uint32_t hostUs;
} code_stat_t;

// One pool entry. The io task writes it before posting a job and reads it after the job is done; the jobs write only
// the result fields and `run` (the instance), and the STOP job hands the entry back by clearing `used`.
typedef struct {
  drv_job_t     job;          // the hook's job: start, poll or write
  drv_job_t     safeJob;      // drv_safe
  drv_job_t     stopJob;      // drv_stop and the release of everything
  volatile bool used;         // claimed by a node; cleared last by its STOP job
  uint16_t      gen;          // counts claims, so a stale index in a node's state finds nothing
  uint8_t       kind;         // job_kind_t of `job`
  bool          pending;      // `job` was posted and its result not taken yet
  bool          actuator;
  bool          inited;       // drv_init succeeded on the current instance
  bool          stopCall;     // the STOP job calls drv_stop
  bool          stopSafe;     // … and sends the safe bytes after it
  volatile bool retired;      // its node is gone and the STOP job has not run yet
  bool          safePosted;   // safeJob was posted (it runs drv_safe until safeJob.done)
  bool          dirtyInputs;  // what the posted write carries (handed back when it fails)
  bool          dirtyParams;
  uint8_t       exports;      // bit (1 << vm_fn_t) per function of the instance
  err_t         err;          // result of `job`
  node_err_t    nodeErr;
  code_use_t    use;          // instructions and import time of `job` (poll and write)
  uint8_t       safeCount;    // the actuator's safe bytes, built from the parameters at start
  uint8_t       safeLen[kDrvMaxSafe];
  uint8_t       safe[kDrvMaxSafe][kI2cXferMax];
  code_stat_t   stats[kStatSecs];
  code_run_t    run;
} code_slot_t;

// Node state: no pointers (it may be carried to a new graph by memcpy).
typedef struct {
  int8_t        slot;  // pool entry, -1 = none
  uint16_t      gen;
  uint8_t       addr;
  int8_t        muxCh;
  uint8_t       cs;
  volatile bool hasWrite;     // the instance has drv_write (known after its start)
  volatile bool inputsDirty;  // control → io: an input changed
  volatile bool paramsDirty;  // link → io: a live parameter changed
  vm_in_t       in[kDrvMaxPorts];    // captured inputs (cz_in)
  float         last[kDrvMaxPorts];  // last valid value of each input
  code_out_t    pub[kDrvMaxPorts];   // outputs published by the io task
  char          pubText[kDrvMaxPorts][kTextMax];
} code_state_t;

static code_slot_t * m_pool;  // kDrvCodeSlots entries

static const drv_model_t * modelOf( const node_ctx_t * t_n ) { return t_n->entry->model; }

uint16_t drvCodeStateSize( const drv_model_t * t_m ) {

  (void)t_m;
  return (uint16_t)sizeof( code_state_t );
}

void drvCodeInit( void ) {

  if ( !m_pool ) {

    m_pool = memCalloc( kDrvCodeSlots * sizeof *m_pool, MEM_BIG );
  }
}

void drvCodeReset( void ) {

  for ( int k = 0; m_pool && k < kDrvCodeSlots; ++k ) {

    codeRunClose( &m_pool[k].run );
    kvstoreClose( m_pool[k].run.store );
  }
  memFree( m_pool );
  m_pool = NULL;
  codeModReset();
}

int drvCodeSlotsUsed( void ) {

  int n = 0;
  for ( int k = 0; m_pool && k < kDrvCodeSlots; ++k ) {

    n += m_pool[k].used ? 1 : 0;
  }
  return n;
}

bool drvCodeActuatorStopping( void ) {

  for ( int k = 0; m_pool && k < kDrvCodeSlots; ++k ) {

    if ( m_pool[k].used && m_pool[k].retired && m_pool[k].actuator ) {

      return true;
    }
  }
  return false;
}

static code_slot_t * slotOf( const node_ctx_t * t_n ) {

  const code_state_t * s = t_n->state;
  if ( !m_pool || s->slot < 0 || s->slot >= kDrvCodeSlots ) {

    return NULL;
  }
  code_slot_t * e = &m_pool[s->slot];
  return e->used && e->gen == s->gen ? e : NULL;
}

// ---------------------------------------------------------------- jobs (drvvm task; inline: the poster)

static uint8_t exportsOf( const code_run_t * t_r ) {

  uint8_t bits = 0;
  for ( int fn = 0; fn < VM_FN_COUNT; ++fn ) {

    bits |= codeRunHas( t_r, (vm_fn_t)fn ) ? (uint8_t)( 1u << fn ) : 0;
  }
  return bits;
}

// Calls t_fn and keeps its result; a dead instance is freed at once (the next start makes a new one).
static bool callFn( code_slot_t * t_e, vm_fn_t t_fn ) {

  vm_result_t res;
  codeRunCall( &t_e->run, t_fn, &res );
  t_e->use = ( code_use_t ){ .insns = res.insns, .hostUs = res.hostUs };
  t_e->err = codeRunResult( t_fn, &res, &t_e->nodeErr );
  if ( !t_e->run.alive ) {

    codeRunClose( &t_e->run );
  }
  return ERR_OK == t_e->err;
}

static void sendSafe( const code_slot_t * t_e ) {

  const code_run_t * r   = &t_e->run;
  spibus_dev_t       dev = { .hz = r->spiHz, .mode = r->spiMode, .cs = r->spiCs, .dc = -1 };
  for ( uint8_t k = 0; k < t_e->safeCount; ++k ) {

    switch ( r->bus ) {  // best effort: a device that does not answer cannot be held either

      case DRV_BUS_I2C: i2cbusXfer( r->muxCh, r->addr, t_e->safe[k], t_e->safeLen[k], NULL, 0 ); break;
      case DRV_BUS_SPI: spibusXfer( &dev, t_e->safe[k], NULL, t_e->safeLen[k] ); break;
      case DRV_BUS_UART: uartportWrite( t_e->safe[k], t_e->safeLen[k] ); break;
      default: break;
    }
  }
}

// START: a fresh instance with fresh outputs, then drv_detect (if it has one) and drv_init.
static void jobStart( drv_job_t * t_job ) {

  code_slot_t * e = t_job->ctx;
  code_run_t *  r = &e->run;
  vm_result_t   res;
  e->inited       = false;
  e->err          = ERR_OK;
  memset( &e->nodeErr, 0, sizeof e->nodeErr );
  memset( r->out, 0, sizeof r->out );
  if ( !r->store ) {

    r->store = kvstoreOpen( r->id );  // NULL when no store is left: gets find nothing, sets have no space
  }
  if ( VM_OK != codeRunOpen( r, NULL, 0, &res ) ) {

    e->err = codeRunResult( VM_FN_INIT, &res, &e->nodeErr );
    strCopy( e->nodeErr.op, sizeof e->nodeErr.op, "load" );
    return;
  }
  e->exports = exportsOf( r );
  if ( codeRunHas( r, VM_FN_DETECT ) && !callFn( e, VM_FN_DETECT ) ) {

    return;
  }
  e->inited = callFn( e, VM_FN_INIT );
}

static void jobPoll( drv_job_t * t_job ) { callFn( t_job->ctx, VM_FN_POLL ); }

static void jobWrite( drv_job_t * t_job ) { callFn( t_job->ctx, VM_FN_WRITE ); }

// drv_safe after the host's bytes (§2.10); queued behind whatever was pending, so it sees the instance that came of it.
static void jobSafe( drv_job_t * t_job ) {

  code_slot_t * e = t_job->ctx;
  vm_result_t   res;
  if ( e->run.alive && codeRunHas( &e->run, VM_FN_SAFE ) ) {

    if ( VM_OK != codeRunCall( &e->run, VM_FN_SAFE, &res ) ) {  // the host's safe bytes went out already

      logWrite( HAL_LOG_WARN, "%s: drv_safe failed (%s)", e->run.node, res.msg );
    }
    if ( !e->run.alive ) {

      codeRunClose( &e->run );
    }
  }
}

// STOP: drv_stop, the safe bytes, then everything is released and the entry handed back.
static void jobStop( drv_job_t * t_job ) {

  code_slot_t * e = t_job->ctx;
  vm_result_t   res;
  if ( e->stopCall && e->run.alive && e->inited && codeRunHas( &e->run, VM_FN_STOP ) ) {

    if ( VM_OK != codeRunCall( &e->run, VM_FN_STOP, &res ) ) {

      logWrite( HAL_LOG_WARN, "%s: drv_stop failed (%s)", e->run.node, res.msg );
    }
  }
  if ( e->stopSafe ) {

    sendSafe( e );
  }
  codeRunClose( &e->run );
  kvstoreClose( e->run.store );
  e->run.store = NULL;
  e->pending   = false;
  e->gen++;
  e->retired = false;
  e->used    = false;  // last: the io task may claim the entry from now on
}

// ---------------------------------------------------------------- io task helpers

// The safe bytes of an actuator, built once per start from its parameters (the templates live in the model, which
// a retired node's STOP job may outlive).
static err_t captureXfer( drv_bus_t * t_bus, uint8_t t_addr, bool t_aux, const uint8_t * t_w, size_t t_wn, uint8_t * t_r,
                          size_t t_rn ) {

  code_slot_t * e = t_bus->ctx;
  (void)t_addr;
  (void)t_aux;
  (void)t_r;
  (void)t_rn;
  if ( e->safeCount < kDrvMaxSafe && t_wn && t_wn <= kI2cXferMax ) {

    memcpy( e->safe[e->safeCount], t_w, t_wn );
    e->safeLen[e->safeCount++] = (uint8_t)t_wn;
  }
  return ERR_OK;
}

static err_t captureIo( drv_bus_t * t_bus, drv_io_t * t_io ) {

  return captureXfer( t_bus, 0, false, t_io->w, t_io->wn, NULL, 0 );
}

static void buildSafe( node_ctx_t * t_n, code_slot_t * t_e ) {

  const drv_model_t * m = modelOf( t_n );
  double              nums[kSafeNums] = { 0 };
  uint16_t            lens[kDrvMaxBufs] = { 0 };
  uint8_t             buf[1];
  node_err_t          err;
  t_e->safeCount = 0;
  if ( !m->actuator || m->slotCount > kSafeNums ) {

    return;
  }
  for ( uint8_t k = 0; k < m->paramCount; ++k ) {

    nums[k] = t_n->params[k].num;
  }
  drv_inst_t inst = { .m = m, .nums = nums, .bufs = buf, .bufLens = lens, .addr = ( (code_state_t *)t_n->state )->addr };
  drv_bus_t  bus  = { .xfer = captureXfer, .io = captureIo, .ctx = t_e };
  drvExecSafe( &inst, &bus, &err );
}

// Copies the captured inputs and the parameters into the entry; t_take takes the dirty flags (start, write).
static void snapshot( node_ctx_t * t_n, code_slot_t * t_e, bool t_take ) {

  code_state_t * s = t_n->state;
  runtimeLock();
  memcpy( t_e->run.in, s->in, sizeof t_e->run.in );
  codeRunParams( &t_e->run, t_n->params );
  t_e->dirtyInputs = s->inputsDirty;
  t_e->dirtyParams = s->paramsDirty;
  if ( t_take ) {

    s->inputsDirty = false;
    s->paramsDirty = false;
  }
  runtimeUnlock();
}

static void publish( node_ctx_t * t_n, const code_slot_t * t_e ) {

  code_state_t * s = t_n->state;
  runtimeLock();
  memcpy( s->pub, t_e->run.out, sizeof s->pub );
  memcpy( s->pubText, t_e->run.outText, sizeof s->pubText );
  runtimeUnlock();
}

static void invalidate( node_ctx_t * t_n ) {

  code_state_t * s = t_n->state;
  runtimeLock();
  memset( s->pub, 0, sizeof s->pub );
  runtimeUnlock();
}

// A write that did not get through goes again (the scheduler retries it).
static void requeue( node_ctx_t * t_n, bool t_inputs, bool t_params ) {

  code_state_t * s = t_n->state;
  runtimeLock();
  s->inputsDirty |= t_inputs;
  s->paramsDirty |= t_params;
  t_n->ioWritePending = true;
  runtimeUnlock();
}

static void noteStats( code_slot_t * t_e ) {

  uint32_t      sec = (uint32_t)( i2cbusNowUs() / 1000000u );
  code_stat_t * b   = &t_e->stats[sec % kStatSecs];
  if ( b->sec != sec ) {

    *b = ( code_stat_t ){ .sec = sec };
  }
  b->insns  = t_e->use.insns > b->insns ? t_e->use.insns : b->insns;
  b->hostUs = t_e->use.hostUs > b->hostUs ? t_e->use.hostUs : b->hostUs;
}

static void setErr( node_ctx_t * t_n, const char * t_seq, const char * t_op, err_t t_err, const char * t_msg ) {

  node_err_t * e = &t_n->ioErr;
  memset( e, 0, sizeof *e );
  strCopy( e->seq, sizeof e->seq, t_seq );
  strCopy( e->op, sizeof e->op, t_op );
  strCopy( e->code, sizeof e->code, errName( t_err ) );
  strCopy( e->msg, sizeof e->msg, t_msg );
}

// ---------------------------------------------------------------- results back in the io task

static err_t finishStart( node_ctx_t * t_n, code_slot_t * t_e ) {

  code_state_t * s = t_n->state;
  s->hasWrite      = 0 != ( t_e->exports & ( 1u << VM_FN_WRITE ) );
  if ( ERR_OK != t_e->err ) {

    t_n->ioErr = t_e->nodeErr;
    return t_e->err;
  }
  if ( s->hasWrite ) {

    requeue( t_n, true, false );  // the device starts from the current inputs and parameters
  }
  return ERR_OK;
}

static err_t finishRun( node_ctx_t * t_n, code_slot_t * t_e ) {

  noteStats( t_e );
  if ( ERR_OK == t_e->err ) {

    return ERR_OK;
  }
  t_n->ioErr = t_e->nodeErr;
  if ( JOB_WRITE == t_e->kind ) {

    requeue( t_n, t_e->dirtyInputs, t_e->dirtyParams );
  }
  else if ( ERR_REFUSED == t_e->err && t_n->ioHeld ) {

    invalidate( t_n );  // a held actuator's poll that would send: the values from before the hold are no longer true
  }
  return t_e->err;
}

// drv_safe is queued or running: the io task leaves the instance's inputs, parameters and outputs alone until it is
// done, so the package never sees them change in the middle of a call.
static bool safeBusy( const code_slot_t * t_e ) { return t_e->safePosted && !t_e->safeJob.done; }

// The hook's job is done: outputs and result go to the node.
static err_t collect( node_ctx_t * t_n, code_slot_t * t_e ) {

  if ( !t_e->job.done || safeBusy( t_e ) ) {

    return ERR_PENDING;
  }
  t_e->pending = false;
  publish( t_n, t_e );
  return JOB_START == t_e->kind ? finishStart( t_n, t_e ) : finishRun( t_n, t_e );
}

static err_t post( node_ctx_t * t_n, code_slot_t * t_e, uint8_t t_kind, void ( *t_fn )( drv_job_t * ) ) {

  t_e->kind     = t_kind;
  t_e->job      = ( drv_job_t ){ .fn = t_fn, .ctx = t_e };
  t_e->pending  = true;
  t_e->run.held = t_n->ioHeld;
  if ( !drvWorkPost( &t_e->job ) ) {

    t_e->pending = false;
    setErr( t_n, JOB_START == t_kind ? "init" : "node", "", ERR_BUSY, "the code work queue is full" );
    return ERR_BUSY;
  }
  return collect( t_n, t_e );
}

// A free pool entry for the node, set up from its model; NULL when every entry is taken.
static code_slot_t * claim( node_ctx_t * t_n ) {

  code_state_t * s = t_n->state;
  for ( int k = 0; m_pool && k < kDrvCodeSlots; ++k ) {

    code_slot_t * e = &m_pool[k];
    if ( e->used || e->job.queued || e->safeJob.queued || e->stopJob.queued ) {

      continue;
    }
    uint16_t gen = e->gen;
    memset( e, 0, sizeof *e );
    e->gen      = gen;
    e->actuator = modelOf( t_n )->actuator;
    codeRunSetup( &e->run, modelOf( t_n ), s->addr, s->muxCh, s->cs );
    strCopy( e->run.node, sizeof e->run.node, t_n->id );
    e->used      = true;
    s->slot      = (int8_t)k;
    s->gen       = gen;
    t_n->ioClaim = true;
    return e;
  }
  return NULL;
}

// ---------------------------------------------------------------- io hooks

static err_t ioStart( node_ctx_t * t_n ) {

  code_slot_t * e = slotOf( t_n );
  if ( e && e->pending ) {

    return collect( t_n, e );
  }
  if ( e && safeBusy( e ) ) {

    return ERR_PENDING;
  }
  if ( !e && !( e = claim( t_n ) ) ) {

    if ( drvWorkPending() ) {

      return ERR_PENDING;  // entries come free when the queued STOP jobs of a retired graph have run
    }
    setErr( t_n, "init", "load", ERR_NO_MEMORY, "no code instance left" );
    return ERR_NO_MEMORY;
  }
  err_t err = drvUartOpen( modelOf( t_n ) );  // stays open while the configuration uses it (iosched closes it)
  if ( ERR_OK != err ) {

    setErr( t_n, "init", "", err, "the J40 UART could not be opened" );
    return err;
  }
  buildSafe( t_n, e );
  snapshot( t_n, e, true );
  return post( t_n, e, JOB_START, jobStart );
}

// The node holds no instance (it cannot happen while it runs): it starts over like after a trap.
static err_t gone( node_ctx_t * t_n, const char * t_op ) {

  setErr( t_n, "node", t_op, ERR_TRAP, "the code instance is gone" );
  return ERR_TRAP;
}

static err_t ioPoll( node_ctx_t * t_n ) {

  code_slot_t * e = slotOf( t_n );
  if ( !e ) {

    return gone( t_n, "drv_poll" );
  }
  if ( e->pending || safeBusy( e ) ) {

    return e->pending ? collect( t_n, e ) : ERR_PENDING;
  }
  snapshot( t_n, e, false );
  return post( t_n, e, JOB_POLL, jobPoll );
}

static err_t ioWrite( node_ctx_t * t_n ) {

  code_slot_t * e = slotOf( t_n );
  if ( !e ) {

    return gone( t_n, "drv_write" );
  }
  if ( e->pending || safeBusy( e ) ) {

    return e->pending ? collect( t_n, e ) : ERR_PENDING;
  }
  snapshot( t_n, e, true );
  if ( !( e->exports & ( 1u << VM_FN_WRITE ) ) || !( e->dirtyInputs || e->dirtyParams ) ) {

    return ERR_OK;
  }
  return post( t_n, e, JOB_WRITE, jobWrite );
}

// Hold (§2.10): held first, so a job running now refuses its next send; then the host's bytes from this task; then
// drv_safe queued, behind a pending start, so the instance that start makes gets it too.
static void ioSafe( node_ctx_t * t_n ) {

  code_slot_t * e = slotOf( t_n );
  if ( !e ) {

    return;
  }
  e->run.held = true;
  sendSafe( e );
  bool wanted = e->pending || ( e->run.alive && ( e->exports & ( 1u << VM_FN_SAFE ) ) );
  if ( wanted && !safeBusy( e ) ) {  // a drv_safe queued or running holds the device already

    e->safeJob    = ( drv_job_t ){ .fn = jobSafe, .ctx = e };
    e->safePosted = drvWorkPost( &e->safeJob );
  }
}

static bool ioActuator( const node_ctx_t * t_n ) { return modelOf( t_n )->actuator; }

// Retire (§2.10): a busy or held actuator gets the host's bytes now and its instance may not send again; the STOP job
// queues behind a pending one. An idle actuator is stopped as in M22: drv_stop, then the safe bytes.
static void ioStop( node_ctx_t * t_n ) {

  code_state_t * s = t_n->state;
  code_slot_t *  e = slotOf( t_n );
  s->slot          = -1;
  if ( !e ) {

    return;
  }
  bool busy = e->pending || IO_BUSY_NONE != t_n->ioBusy;
  if ( e->actuator && ( busy || t_n->ioHeld ) ) {

    e->run.held = true;
    sendSafe( e );
  }
  e->stopCall = !e->run.held;
  e->stopSafe = e->actuator && !e->run.held;
  e->retired  = true;
  e->stopJob  = ( drv_job_t ){ .fn = jobStop, .ctx = e };
  if ( !drvWorkPost( &e->stopJob ) ) {

    jobStop( &e->stopJob );  // cannot happen (the queue has room for every entry's jobs); never leak the entry
  }
}

// Presence check between polls (hot plug): the address alone; SPI, UART and logic have nothing to probe.
static err_t ioProbe( node_ctx_t * t_n ) {

  const code_state_t * s = t_n->state;
  if ( DRV_BUS_I2C != modelOf( t_n )->bus ) {

    return ERR_OK;
  }
  err_t err = i2cbusXfer( s->muxCh, s->addr, NULL, 0, NULL, 0 );
  if ( ERR_OK != err ) {

    char msg[32];
    snprintf( msg, sizeof msg, "%s 0x%02X", ERR_NACK == err ? "no answer from" : "bus error at", s->addr );
    setErr( t_n, "probe", "", err, msg );
  }
  return err;
}

// ---------------------------------------------------------------- control and link task

static float inputValue( node_ctx_t * t_n, const drv_port_t * t_p, uint8_t t_k, float t_last, bool * t_valid ) {

  const value_t * v = nodeIn( t_n, t_k );
  *t_valid          = v->valid;
  if ( !v->valid ) {

    return t_p->hasSafe ? (float)t_p->safe : t_last;  // §2.5: the safe value, else the last valid one
  }
  switch ( t_p->type ) {

    case VAL_BOOL: return v->b ? 1.0f : 0.0f;
    case VAL_COLOR: return (float)v->color;
    default: return v->num;
  }
}

static bool sameIn( const vm_in_t * t_a, const vm_in_t * t_b ) {

  return t_a->valid == t_b->valid && ( t_a->num == t_b->num || ( isnan( t_a->num ) && isnan( t_b->num ) ) );
}

static void captureInputs( node_ctx_t * t_n, code_state_t * t_s, const drv_model_t * t_m ) {

  bool changed = false;
  for ( uint8_t k = 0; k < t_m->inCount; ++k ) {

    bool    valid;
    float   num = inputValue( t_n, &t_m->inputs[k], k, t_s->last[k], &valid );
    vm_in_t v   = codeRunIn( num, valid );
    changed |= !sameIn( &v, &t_s->in[k] );
    t_s->in[k] = v;
    if ( valid ) {

      t_s->last[k] = num;
    }
  }
  if ( changed && t_s->hasWrite ) {

    t_s->inputsDirty    = true;
    t_n->ioWritePending = true;
  }
}

// Outputs reach the graph one tick after the poll that computed them (§2.10 "one step behind").
static void showOutputs( node_ctx_t * t_n, const code_state_t * t_s, const drv_model_t * t_m ) {

  bool ok = NODE_OK == t_n->status || NODE_DISARMED == t_n->status;  // a held actuator's reads stay live
  for ( uint8_t k = 0; k < t_m->outCount; ++k ) {

    const code_out_t * o = &t_s->pub[k];
    if ( !ok || !o->valid ) outInvalid( t_n, k );
    else if ( VAL_BOOL == t_m->outputs[k].type ) outBool( t_n, k, 0 != o->bits );
    else if ( VAL_COLOR == t_m->outputs[k].type ) outColor( t_n, k, o->bits );
    else if ( VAL_TEXT == t_m->outputs[k].type ) outText( t_n, k, t_s->pubText[k] );
    else outNum( t_n, k, o->num );
  }
}

static void tick( node_ctx_t * t_n ) {

  const drv_model_t * m = modelOf( t_n );
  captureInputs( t_n, t_n->state, m );
  showOutputs( t_n, t_n->state, m );
}

static err_t init( node_ctx_t * t_n ) {

  const drv_model_t * m = modelOf( t_n );
  code_state_t *      s = t_n->state;
  drvCodeInit();
  if ( !m_pool ) {

    return ERR_NO_MEMORY;
  }
  s->slot  = -1;
  s->addr  = DRV_BUS_I2C == m->bus ? (uint8_t)paramNum( t_n, "addr" ) : 0;
  s->muxCh = DRV_BUS_I2C == m->bus ? (int8_t)paramNum( t_n, "mux_ch" ) : -1;
  s->cs    = DRV_BUS_SPI == m->bus && 0 == strcmp( paramStr( t_n, "cs" ), "io2" );
  for ( uint8_t k = 0; k < kDrvMaxPorts; ++k ) {

    float def   = k < m->inCount ? (float)m->inputs[k].def : 0.0f;
    s->in[k]    = codeRunIn( def, true );
    s->last[k]  = def;
    s->pub[k]   = ( code_out_t ){ 0 };
  }
  t_n->ioEveryMs    = m->pollEveryMs;
  t_n->ioWriteMinMs = m->writeMinMs;
  nodeSetState( t_n, NODE_INIT, NULL );
  return ERR_OK;
}

// Link task (graph.param), under the runtime lock: a live parameter goes to drv_write, any other starts the
// instance again with the new value.
static err_t param( node_ctx_t * t_n, const char * t_id ) {

  const drv_model_t * m = modelOf( t_n );
  code_state_t *      s = t_n->state;
  int                 k = paramIndex( t_n->desc, t_id );
  if ( k >= 0 && k < m->paramCount && m->paramLive[k] && s->hasWrite ) {

    s->paramsDirty      = true;
    t_n->ioWritePending = true;
  }
  else if ( k >= 0 && k < m->paramCount ) {

    t_n->ioRestart = true;
  }
  return ERR_OK;
}

bool drvCodeStats( const node_ctx_t * t_n, drv_code_stats_t * t_out ) {

  if ( t_n->type != &g_drvCodeNodeType ) {

    return false;
  }
  const code_slot_t * e   = slotOf( t_n );
  uint32_t            sec = (uint32_t)( i2cbusNowUs() / 1000000u ), us = 0;
  *t_out                  = ( drv_code_stats_t ){ .backend = modelOf( t_n )->backend };
  for ( int k = 0; e && k < kStatSecs; ++k ) {

    const code_stat_t * b = &e->stats[k];
    if ( b->sec + kStatSecs > sec ) {

      t_out->insns = b->insns > t_out->insns ? b->insns : t_out->insns;
      us           = b->hostUs > us ? b->hostUs : us;
    }
  }
  t_out->hostMs = (float)us / 1000.0f;
  return true;
}

static const node_io_t kIo = {
  .start = ioStart, .poll = ioPoll, .write = ioWrite, .stop = ioStop, .probe = ioProbe, .actuator = ioActuator,
  .safe = ioSafe,
};

const node_type_t g_drvCodeNodeType = {
  .type = "drv", .rev = 1, .descriptor = "{}", .init = init, .tick = tick, .param = param, .io = &kIo,
};
