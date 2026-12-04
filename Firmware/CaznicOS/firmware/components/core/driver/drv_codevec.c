// drv_codevec.c – Vector runner of code packages (M23 contract §2.7). Each vector gets a fresh instance, a scratch
// store and a virtual clock that starts at 0 and only moves with cz_delay_us, UART timeouts and logic steps. A phase
// replays its transcript through the strict bus of drv_vectors, so mismatches read as they do for declarative drivers.
#include "driver/drv_codevec.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "base/json.h"
#include "base/mem.h"
#include "driver/drv_bench.h"
#include "driver/drv_work.h"

enum { kVecPollsMax = 1000 };  // drv_poll calls of all logic steps of all vectors together: a check stays short

typedef struct {
  const drv_model_t * m;
  drv_codevec_t *     o;
  code_run_t *        r;
  drv_bench_t         b;
  uint64_t            clock;  // the vector's virtual clock (µs)
  uint32_t            polls;  // logic polls of this run so far (kVecPollsMax)
  char *              msg;
  size_t              size;
} vec_t;

uint8_t drvCodeVecBackend( const drv_model_t * t_m, uint8_t t_backend ) {

  if ( DRV_CODE_NONE != t_backend ) {

    return t_backend;
  }
  if ( DRV_CODE_NONE != t_m->backend ) {

    return t_m->backend;
  }
  return drvNativeFind( t_m->id ) ? DRV_CODE_NATIVE : DRV_CODE_WASM;
}

static void noteUse( vec_t * t_v, vm_fn_t t_fn, const vm_result_t * t_res ) {

  code_use_t * u = &t_v->o->use[t_fn];
  u->insns       = t_res->insns > u->insns ? t_res->insns : u->insns;
  u->hostUs      = t_res->hostUs > u->hostUs ? t_res->hostUs : u->hostUs;
  t_v->o->ran[t_fn] = true;
}

// Calls t_fn; false with the node error in *t_e when it failed (trap, budget, negative return).
static bool call( vec_t * t_v, vm_fn_t t_fn, node_err_t * t_e ) {

  vm_result_t res;
  codeRunCall( t_v->r, t_fn, &res );
  noteUse( t_v, t_fn, &res );
  return ERR_OK == codeRunResult( t_fn, &res, t_e );
}

// A fresh instance for one vector; false with "load: …" in the message.
static bool openInstance( vec_t * t_v ) {

  vm_result_t res;
  if ( VM_OK != codeRunOpen( t_v->r, t_v->o->wasm, t_v->o->wasmLen, &res ) ) {

    if ( !t_v->o->loadMsg[0] ) {

      snprintf( t_v->o->loadMsg, sizeof t_v->o->loadMsg, "%s", res.msg );
      t_v->o->loadStatus = (uint8_t)res.status;
    }
    snprintf( t_v->msg, t_v->size, "load: %s", res.msg );
    return false;
  }
  t_v->o->loaded = true;
  for ( int fn = 0; fn < VM_FN_COUNT; ++fn ) {

    t_v->o->exports |= codeRunHas( t_v->r, (vm_fn_t)fn ) ? (uint8_t)( 1u << fn ) : 0;
  }
  return true;
}

// ---------------------------------------------------------------- driver packages

// One phase against its transcript: the host safe bytes first when t_hostSafe, then t_fn if the package has it.
static bool phase( vec_t * t_v, const cJSON * t_vec, const char * t_name, vm_fn_t t_fn, bool t_hostSafe ) {

  const cJSON * lines = cJSON_GetObjectItemCaseSensitive( t_vec, t_name );
  drv_script_t  s;
  drv_bus_t     bus;
  node_err_t    e   = { 0 };
  err_t         err = ERR_OK;
  char          why[sizeof e.msg + sizeof e.code + sizeof e.op + 8] = "";
  drvScriptBus( &s, &bus, cJSON_IsArray( lines ) ? lines : NULL, t_name, t_v->r->addr );
  bus.nowUs   = t_v->clock;
  t_v->r->via = &bus;
  if ( t_hostSafe ) {

    err = drvExecSafe( &t_v->b.inst, &bus, &e );
  }
  if ( ERR_OK == err && !s.failed && codeRunHas( t_v->r, t_fn ) ) {

    err = call( t_v, t_fn, &e ) ? ERR_OK : ERR_CHECK;
  }
  if ( ERR_OK != err ) {

    snprintf( why, sizeof why, "%s (%s, %s)", e.msg, e.code, e.op );
  }
  t_v->clock  = bus.nowUs;
  t_v->r->via = NULL;
  return drvScriptEnd( &s, err, why, t_v->msg, t_v->size );
}

// A phase the vector names needs the function (detect and write are optional exports).
static bool needs( vec_t * t_v, const cJSON * t_vec, const char * t_name, vm_fn_t t_fn ) {

  if ( cJSON_GetObjectItemCaseSensitive( t_vec, t_name ) && !codeRunHas( t_v->r, t_fn ) ) {

    snprintf( t_v->msg, t_v->size, "%s: the package has no %s", t_name, vmFnName( t_fn ) );
    return false;
  }
  return true;
}

static bool has( const cJSON * t_vec, const char * t_key ) { return NULL != cJSON_GetObjectItemCaseSensitive( t_vec, t_key ); }

// ---------------------------------------------------------------- expect

static int outIndex( const drv_model_t * t_m, const char * t_id ) {

  for ( uint8_t k = 0; k < t_m->outCount; ++k ) {

    if ( 0 == strcmp( t_m->outputs[k].id, t_id ) ) {

      return k;
    }
  }
  return -1;
}

static bool expectMatch( const code_run_t * t_r, int t_k, const cJSON * t_exp ) {

  const code_out_t * o    = &t_r->out[t_k];
  const cJSON *      want = cJSON_IsArray( t_exp ) ? cJSON_GetArrayItem( t_exp, 0 ) : t_exp;
  const cJSON *      tol  = cJSON_IsArray( t_exp ) ? cJSON_GetArrayItem( t_exp, 1 ) : NULL;
  uint32_t           rgb  = 0;
  if ( cJSON_IsNull( t_exp ) ) {

    return !o->valid;
  }
  if ( !o->valid ) {

    return false;
  }
  if ( cJSON_IsBool( t_exp ) ) {

    return ( 0 != o->num ) == cJSON_IsTrue( t_exp );
  }
  if ( cJSON_IsString( t_exp ) && VAL_TEXT == t_r->outType[t_k] ) {

    return 0 == strcmp( t_r->outText[t_k], t_exp->valuestring );
  }
  if ( cJSON_IsString( t_exp ) && VAL_COLOR == t_r->outType[t_k] && valueColorParse( t_exp->valuestring, &rgb ) ) {

    return o->bits == rgb;
  }
  if ( !cJSON_IsNumber( want ) ) {

    return false;
  }
  // Outputs are f32 (cz_out): the slack covers its rounding of the expected double.
  double slack = ( cJSON_IsNumber( tol ) ? tol->valuedouble : 0 ) + 1e-6 * fmax( 1.0, fabs( want->valuedouble ) );
  return fabs( (double)o->num - want->valuedouble ) <= slack;
}

static void describeOut( const code_run_t * t_r, int t_k, char * t_out, size_t t_size ) {

  const code_out_t * o = &t_r->out[t_k];
  if ( !o->valid ) snprintf( t_out, t_size, "null" );
  else if ( VAL_TEXT == t_r->outType[t_k] ) snprintf( t_out, t_size, "\"%.31s\"", t_r->outText[t_k] );
  else if ( VAL_BOOL == t_r->outType[t_k] ) snprintf( t_out, t_size, "%s", o->num ? "true" : "false" );
  else snprintf( t_out, t_size, "%.6g", (double)o->num );
}

// Compares t_expect (an object or NULL); false with "<prefix><out> is 2, expected 3".
static bool checkExpect( vec_t * t_v, const cJSON * t_expect, const char * t_prefix ) {

  const cJSON * it;
  if ( t_expect && !cJSON_IsObject( t_expect ) ) {

    snprintf( t_v->msg, t_v->size, "%sexpect: must be an object of output id → value", t_prefix );
    return false;
  }
  cJSON_ArrayForEach( it, t_expect ) {

    int k = outIndex( t_v->m, it->string );
    if ( k < 0 ) {

      snprintf( t_v->msg, t_v->size, "%sexpect: \"%.20s\" is not an output", t_prefix, it->string );
      return false;
    }
    if ( !expectMatch( t_v->r, k, it ) ) {

      char   have[40];
      char * want = cJSON_PrintUnformatted( it );
      describeOut( t_v->r, k, have, sizeof have );
      snprintf( t_v->msg, t_v->size, "%s%s is %s, expected %.40s", t_prefix, it->string, have, want ? want : "?" );
      memFree( want );
      return false;
    }
  }
  return true;
}

// ---------------------------------------------------------------- inputs

static void setIn( vec_t * t_v, uint8_t t_k, float t_num, bool t_valid ) { t_v->r->in[t_k] = codeRunIn( t_num, t_valid ); }

static void benchToRun( vec_t * t_v ) {

  codeRunParams( t_v->r, t_v->b.params->v );
  for ( uint8_t k = 0; k < t_v->m->inCount; ++k ) {

    setIn( t_v, k, (float)t_v->b.inst.nums[t_v->m->inBase + k], true );
  }
}

static int inIndex( const drv_model_t * t_m, const char * t_id ) {

  for ( uint8_t k = 0; k < t_m->inCount; ++k ) {

    if ( 0 == strcmp( t_m->inputs[k].id, t_id ) ) {

      return k;
    }
  }
  return -1;
}

// A logic step's inputs: null makes an input invalid (cz_in then gives its safe value, else the last valid one).
// Sets *t_changed when a value or its validity changed.
static bool stepInputs( vec_t * t_v, const cJSON * t_in, float * t_last, int t_step, bool * t_changed ) {

  const cJSON * it;
  if ( t_in && !cJSON_IsObject( t_in ) ) {

    snprintf( t_v->msg, t_v->size, "step %d: inputs: must be an object of input id → value", t_step );
    return false;
  }
  cJSON_ArrayForEach( it, t_in ) {

    int      k   = inIndex( t_v->m, it->string );
    uint32_t rgb = 0;
    float    num = 0;
    bool     ok  = k >= 0;
    if ( ok && cJSON_IsNumber( it ) ) num = (float)it->valuedouble;
    else if ( ok && cJSON_IsBool( it ) ) num = cJSON_IsTrue( it ) ? 1.0f : 0.0f;
    else if ( ok && cJSON_IsString( it ) && valueColorParse( it->valuestring, &rgb ) ) num = (float)rgb;
    else if ( ok && cJSON_IsNull( it ) ) {

      const drv_port_t * p = &t_v->m->inputs[k];
      vm_in_t            v = codeRunIn( p->hasSafe ? (float)p->safe : t_last[k], false );
      *t_changed |= t_v->r->in[k].valid || v.num != t_v->r->in[k].num;
      t_v->r->in[k] = v;
      continue;
    }
    else {

      snprintf( t_v->msg, t_v->size, "step %d: inputs: \"%.20s\" is not an input or has a wrong value", t_step, it->string );
      return false;
    }
    *t_changed |= !t_v->r->in[k].valid || num != t_v->r->in[k].num;
    setIn( t_v, (uint8_t)k, num, true );
    t_last[k] = num;
  }
  return true;
}

// ---------------------------------------------------------------- vectors

static bool driverVector( vec_t * t_v, const cJSON * t_vec ) {

  return needs( t_v, t_vec, "detect", VM_FN_DETECT ) && needs( t_v, t_vec, "write", VM_FN_WRITE ) &&
         ( !has( t_vec, "detect" ) || phase( t_v, t_vec, "detect", VM_FN_DETECT, false ) ) &&
         phase( t_v, t_vec, "init", VM_FN_INIT, false ) &&
         ( !has( t_vec, "write" ) || phase( t_v, t_vec, "write", VM_FN_WRITE, false ) ) &&
         ( !has( t_vec, "poll" ) || phase( t_v, t_vec, "poll", VM_FN_POLL, false ) ) &&
         checkExpect( t_v, cJSON_GetObjectItemCaseSensitive( t_vec, "expect" ), "" ) &&
         ( !has( t_vec, "safe" ) || phase( t_v, t_vec, "safe", VM_FN_SAFE, true ) );
}

// A logic call on the virtual clock; false with "<prefix><fn>: <msg>".
static bool logicCall( vec_t * t_v, drv_bus_t * t_bus, vm_fn_t t_fn, const char * t_prefix ) {

  node_err_t e;
  t_v->r->via = t_bus;
  bool ok     = call( t_v, t_fn, &e );
  t_v->r->via = NULL;
  if ( !ok ) {

    snprintf( t_v->msg, t_v->size, "%s%s: %s", t_prefix, vmFnName( t_fn ), e.msg );
  }
  return ok;
}

static bool logicStep( vec_t * t_v, drv_bus_t * t_bus, const cJSON * t_step, int t_k, float * t_last ) {

  char          prefix[16];
  bool          changed = 1 == t_k;  // the first step always writes
  const cJSON * after   = cJSON_GetObjectItemCaseSensitive( t_step, "after_ms" );
  uint32_t      period  = t_v->m->periodMs;
  snprintf( prefix, sizeof prefix, "step %d: ", t_k );
  double ms = cJSON_IsNumber( after ) ? after->valuedouble : -1.0;
  if ( !cJSON_IsObject( t_step ) || ms < 0 || ms != floor( ms ) || ( ms > 0 && ( !period || 0 != fmod( ms, period ) ) ) ) {

    snprintf( t_v->msg, t_v->size, "%safter_ms must be a whole multiple of period_ms (%u)", prefix, (unsigned)period );
    return false;
  }
  uint32_t polls = ms > 0 && ms <= (double)kVecPollsMax * period ? (uint32_t)( ms / period ) : 0;  // exact: a multiple
  if ( ms > (double)kVecPollsMax * period || t_v->polls + polls > kVecPollsMax ) {

    snprintf( t_v->msg, t_v->size, "%sthe steps of all vectors together may run drv_poll at most %d times", prefix,
              kVecPollsMax );
    return false;
  }
  t_v->polls += polls;
  if ( !stepInputs( t_v, cJSON_GetObjectItemCaseSensitive( t_step, "inputs" ), t_last, t_k, &changed ) ) {

    return false;
  }
  if ( changed && codeRunHas( t_v->r, VM_FN_WRITE ) && !logicCall( t_v, t_bus, VM_FN_WRITE, prefix ) ) {

    return false;
  }
  for ( uint32_t n = polls; n > 0; --n ) {

    t_bus->nowUs += (uint64_t)period * 1000u;
    if ( !logicCall( t_v, t_bus, VM_FN_POLL, prefix ) ) {

      return false;
    }
  }
  return checkExpect( t_v, cJSON_GetObjectItemCaseSensitive( t_step, "expect" ), prefix );
}

static bool logicVector( vec_t * t_v, const cJSON * t_vec ) {

  drv_bus_t     bus   = { .virtualTime = true };  // no transfers: every bus import is refused before it gets here
  const cJSON * steps = cJSON_GetObjectItemCaseSensitive( t_vec, "steps" );
  const cJSON * it;
  float         last[kDrvMaxPorts];
  int           k = 0;
  for ( uint8_t j = 0; j < t_v->m->inCount; ++j ) {

    last[j] = (float)t_v->m->inputs[j].def;
  }
  if ( !cJSON_IsArray( steps ) ) {

    snprintf( t_v->msg, t_v->size, "steps: must be an array" );
    return false;
  }
  if ( !logicCall( t_v, &bus, VM_FN_INIT, "init: " ) ) {

    return false;
  }
  cJSON_ArrayForEach( it, steps ) {

    if ( !logicStep( t_v, &bus, it, ++k, last ) ) {

      return false;
    }
  }
  return true;
}

static void runVector( vec_t * t_v, const cJSON * t_vec, drv_vector_result_t * t_res ) {

  kv_store_t * scratch = NULL;
  t_v->msg             = t_res->msg;
  t_v->size            = sizeof t_res->msg;
  t_v->clock           = 0;
  t_res->msg[0]        = 0;
  t_res->pass          = false;
  snprintf( t_res->name, sizeof t_res->name, "%s", jsonStr( t_vec, "name", "(unnamed)" ) );
  if ( !cJSON_IsObject( t_vec ) ) {

    snprintf( t_res->msg, sizeof t_res->msg, "a test vector must be an object" );
    return;
  }
  if ( !drvBenchOpen( &t_v->b, t_v->m ) ) {

    snprintf( t_res->msg, sizeof t_res->msg, "out of memory" );
    drvBenchClose( &t_v->b );
    return;
  }
  bool logic = DRV_BUS_NONE == t_v->m->bus;
  codeRunSetup( t_v->r, t_v->m, t_v->m->addrs[0], -1, t_v->m->spi.cs );
  t_v->r->backend = drvCodeVecBackend( t_v->m, t_v->o->backend );
  drvInstReset( &t_v->b.inst );
  if ( drvBenchParams( &t_v->b, cJSON_GetObjectItemCaseSensitive( t_vec, "params" ), t_res->msg, sizeof t_res->msg ) &&
       ( logic || drvBenchInputs( &t_v->b, cJSON_GetObjectItemCaseSensitive( t_vec, "inputs" ), t_res->msg, sizeof t_res->msg ) ) ) {

    benchToRun( t_v );
    scratch       = kvstoreOpenScratch();
    t_v->r->store = scratch;
    t_res->pass   = openInstance( t_v ) && ( logic ? logicVector( t_v, t_vec ) : driverVector( t_v, t_vec ) );
  }
  codeRunClose( t_v->r );
  kvstoreClose( scratch );
  drvBenchClose( &t_v->b );
  if ( t_res->pass ) {

    t_res->msg[0] = 0;
  }
}

// ---------------------------------------------------------------- the job

typedef struct {
  drv_job_t             job;
  const drv_model_t *   m;
  drv_codevec_t *       o;
  drv_vector_result_t * out;
  int                   cap;
  int                   count;
  int                   failed;
  int                   first;  // index of the first failure, -1 = none
  bool                  stopAtFirst;
} vec_job_t;

static void runAll( drv_job_t * t_job ) {

  vec_job_t *   j = t_job->ctx;
  vec_t         v = { .m = j->m, .o = j->o };
  const cJSON * it;
  v.r = memCalloc( sizeof *v.r, MEM_BIG );
  cJSON_ArrayForEach( it, j->m->tests ) {

    drv_vector_result_t res;
    if ( v.r ) runVector( &v, it, &res );
    else res = ( drv_vector_result_t ){ .pass = false, .msg = "out of memory" };
    if ( j->stopAtFirst || j->count < j->cap ) {

      j->out[j->stopAtFirst ? 0 : j->count] = res;  // first failure: the last result is the one asked for
    }
    j->failed += !res.pass;
    if ( !res.pass && j->first < 0 ) {

      j->first = j->count;
    }
    j->count++;
    if ( !res.pass && j->stopAtFirst ) {

      break;
    }
  }
  memFree( v.r );
}

static void runJob( const drv_model_t * t_m, drv_codevec_t * t_o, vec_job_t * t_j ) {

  drv_codevec_t own = { 0 };
  t_j->m            = t_m;
  t_j->o            = t_o ? t_o : &own;
  t_j->first        = -1;
  t_j->job          = ( drv_job_t ){ .fn = runAll, .ctx = t_j };
  drvWorkRun( &t_j->job );
}

int drvCodeVecRun( const drv_model_t * t_m, drv_codevec_t * t_o, drv_vector_result_t * t_out, int t_cap, int * t_count ) {

  vec_job_t j = { .out = t_out, .cap = t_cap };
  runJob( t_m, t_o, &j );
  *t_count = j.count;
  return j.failed;
}

typedef struct {
  drv_job_t       job;
  const uint8_t * wasm;
  size_t          len;
  vm_result_t     res;
} check_job_t;

static void checkModule( drv_job_t * t_job ) {

  check_job_t * j = t_job->ctx;
  vm_module_t * m = vmModuleLoad( j->wasm, j->len, &j->res );
  j->res.status   = m ? VM_OK : j->res.status ? j->res.status : VM_INVALID;
  vmModuleFree( m );
}

bool drvCodeVecCheckModule( const uint8_t * t_wasm, size_t t_len, char * t_msg, size_t t_size ) {

  check_job_t j = { .wasm = t_wasm, .len = t_len };
  j.job         = ( drv_job_t ){ .fn = checkModule, .ctx = &j };
  drvWorkRun( &j.job );
  snprintf( t_msg, t_size, "%s", j.res.msg );
  return VM_OK == j.res.status;
}

static void openOnce( drv_job_t * t_job ) {

  vec_job_t * j   = t_job->ctx;
  char        msg[kVmMsgMax + 8];
  vec_t       v   = { .m = j->m, .o = j->o, .msg = msg, .size = sizeof msg };
  v.r             = memCalloc( sizeof *v.r, MEM_BIG );
  if ( !v.r ) {

    snprintf( j->o->loadMsg, sizeof j->o->loadMsg, "out of memory" );
    j->o->loadStatus = VM_NO_MEMORY;
    return;
  }
  codeRunSetup( v.r, j->m, j->m->addrs[0], -1, j->m->spi.cs );
  v.r->backend = drvCodeVecBackend( j->m, j->o->backend );
  openInstance( &v );
  codeRunClose( v.r );
  memFree( v.r );
}

bool drvCodeVecOpen( const drv_model_t * t_m, drv_codevec_t * t_o ) {

  vec_job_t j = { .m = t_m, .o = t_o };
  j.job       = ( drv_job_t ){ .fn = openOnce, .ctx = &j };
  drvWorkRun( &j.job );
  return t_o->loaded;
}

int drvCodeVecFirstFailure( const drv_model_t * t_m, drv_codevec_t * t_o, drv_vector_result_t * t_out ) {

  vec_job_t j = { .out = t_out, .cap = 1, .stopAtFirst = true };
  runJob( t_m, t_o, &j );
  if ( j.first >= 0 ) {

    return j.first;
  }
  return -1;
}
