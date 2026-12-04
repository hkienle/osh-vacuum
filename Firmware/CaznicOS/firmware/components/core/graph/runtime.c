// runtime.c – The running graph: tick, hot swap with state carry-over, live parameters, overrides (PLAN §4.3).
// Graph lifecycle: compiled (link) → pending → active (swapped in by the control tick) → retired → freed (link, once
// the io task has left it). Only one graph is retired at a time; a swap waits a tick if the previous one is not freed.
#include "graph/runtime.h"

#include <string.h>

#include "base/json.h"
#include "base/log.h"
#include "graph/layers.h"
#include "graph/menu.h"
#include "graph/overrides.h"
#include "graph/params.h"
#include "graph/validate.h"
#include "hal/hal.h"
#include "services/safety.h"

static hal_mutex_t m_mutex;
static graph_t *   m_active;
static graph_t *   m_pending;
static graph_t *   m_retired;
static uint32_t    m_nextGen = 1;
static uint32_t    m_ticks;
static uint32_t    m_tickUs;
static uint32_t    m_tickMaxUs;
// io epoch: the io task marks when it holds a graph; a retired graph is freed once the io task cannot hold it.
static volatile bool     m_ioBusy;
static volatile uint32_t m_ioEpoch;
static uint32_t          m_retireEpoch;
static bool              m_retireBusy;
static volatile bool     m_retireNeedsIo;  // the io task must run stop hooks of the retired graph before it is freed
static volatile bool     m_swapWanted;     // a swap waits for the io task to step out; it does not step in meanwhile
static bool              m_pendingFresh;   // the queued graph starts every node anew (RUNTIME_FRESH)
static char              m_renamedFrom[kCfgIdMax + 1];  // runtimeRenamed: one configuration under two ids until
static char              m_renamedTo[kCfgIdMax + 1];    // the next swap

void runtimeLock( void ) { halMutexLock( m_mutex ); }

void runtimeUnlock( void ) { halMutexUnlock( m_mutex ); }

void runtimeInit( void ) {

  if ( !m_mutex ) {

    m_mutex = halMutexCreate();
  }
  runtimeShutdown();
  menuInit();
  m_ticks     = 0;
  m_nextGen   = 1;
  m_tickMaxUs = 0;
}

// ---------------------------------------------------------------- node lifecycle at a swap

static void nodeStart( node_ctx_t * t_n ) {

  err_t err = t_n->type->init ? t_n->type->init( t_n ) : ERR_OK;
  if ( ERR_OK != err ) {

    t_n->failed = true;
    if ( NODE_ERROR != t_n->status ) {  // keep a more specific error the init hook reported

      nodeFail( t_n, errName( err ), "the module could not start" );
    }
    for ( uint8_t k = 0; k < t_n->desc->outCount; ++k ) {

      outInvalid( t_n, k );
    }
  }
}

static void nodeStop( node_ctx_t * t_n ) {

  if ( t_n->type->deinit && !t_n->failed ) {

    t_n->type->deinit( t_n );
  }
}

// True if node t_old's state may move to t_new: same catalog entry (type, rev, driver version) and no structural
// parameter changed.
static bool canCarry( const node_ctx_t * t_old, const node_ctx_t * t_new ) {

  if ( t_old->entry != t_new->entry || t_old->failed ) {

    return false;
  }
  for ( uint8_t k = 0; k < t_new->desc->paramCount; ++k ) {

    const param_desc_t * d = &t_new->desc->params[k];
    if ( d->rebuild && !paramEqual( d, &t_old->params[k], &t_new->params[k] ) ) {

      return false;
    }
  }
  return true;
}

static void carry( node_ctx_t * t_old, node_ctx_t * t_new ) {

  memcpy( t_new->state, t_old->state, t_new->entry->stateSize );
  for ( uint8_t k = 0; k < t_new->desc->outCount; ++k ) {

    outValue( t_new, k, &t_old->out[k] );
  }
  t_new->status       = t_old->status;
  t_new->hasErr       = t_old->hasErr;
  t_new->err          = t_old->err;
  t_new->periodMs     = t_old->periodMs;
  t_new->ioEveryMs    = t_old->ioEveryMs;
  t_new->ioWriteMinMs = t_old->ioWriteMinMs;
  t_new->ioPhase      = t_old->ioPhase;
  t_new->ioFails      = t_old->ioFails;
  t_new->ioCheck      = t_old->ioCheck;
  t_new->ioReinit     = t_old->ioReinit;
  t_new->ioHeld       = t_old->ioHeld;
  t_new->ioHeldQuiet  = t_old->ioHeldQuiet;
  t_new->ioNextMs     = t_old->ioNextMs;
  t_new->ioProbeMs    = t_old->ioProbeMs;
  t_new->ioLastPollMs = t_old->ioLastPollMs;
  t_new->ioLastWriteMs = t_old->ioLastWriteMs;
  t_new->ioWritePending = t_old->ioWritePending;
  t_new->ioRestart    = t_old->ioRestart;
  t_new->ioBusy       = t_old->ioBusy;   // a code block's pending job (its pool entry is in the state)
  t_new->ioClaim      = t_old->ioClaim;
  // ioOff and ioTraps are not carried: a new configuration gives a stopped code block another chance (§2.10)
  t_old->carried      = true;
  t_new->carried      = true;
  for ( uint8_t k = 0; k < t_new->desc->paramCount; ++k ) {  // changed live parameters: tell the node

    const param_desc_t * d = &t_new->desc->params[k];
    if ( t_new->type->param && !paramEqual( d, &t_old->params[k], &t_new->params[k] ) ) {

      t_new->type->param( t_new, d->id );
    }
  }
}

static const char * cfgIdOf( const graph_t * t_g ) { return t_g->cfg->id ? t_g->cfg->id : ""; }

// True if both graphs run the same configuration: the same id, or the two ids of a rename. State never carries into
// another configuration: a toggle that was on there must not switch on this one's motor.
static bool sameConfig( const graph_t * t_old, const graph_t * t_new ) {

  const char * a = cfgIdOf( t_old );
  const char * b = cfgIdOf( t_new );
  return 0 == strcmp( a, b ) || ( m_renamedFrom[0] && 0 == strcmp( a, m_renamedFrom ) && 0 == strcmp( b, m_renamedTo ) );
}

// Carries state node by node (within one configuration, unless t_fresh), stops the nodes that leave, starts the nodes
// that arrive.
static void transition( graph_t * t_old, graph_t * t_new, bool t_fresh ) {

  for ( uint16_t k = 0; k < t_new->count; ++k ) {

    t_new->nodes[k].tick = m_ticks;  // init hooks may read tickMs()
  }
  for ( uint16_t k = 0; t_old && k < t_old->count; ++k ) {

    t_old->nodes[k].carried = false;  // still set from the swap that brought the old graph in
  }
  bool same = t_old && !t_fresh && sameConfig( t_old, t_new );
  for ( uint16_t k = 0; same && k < t_new->count; ++k ) {

    int j = graphFindNode( t_old, t_new->nodes[k].id );
    if ( j >= 0 && canCarry( &t_old->nodes[j], &t_new->nodes[k] ) ) {

      carry( &t_old->nodes[j], &t_new->nodes[k] );
    }
  }
  for ( uint16_t k = 0; t_old && k < t_old->count; ++k ) {

    if ( !t_old->nodes[k].carried ) {

      nodeStop( &t_old->nodes[k] );
    }
  }
  for ( uint16_t k = 0; k < t_new->count; ++k ) {

    if ( !t_new->nodes[k].carried ) {

      nodeStart( &t_new->nodes[k] );
    }
  }
}

// True if a leaving graph has started I/O nodes whose stop hook must run in the io task.
static bool needsIoStop( const graph_t * t_g ) {

  for ( uint16_t k = 0; t_g && k < t_g->count; ++k ) {

    const node_ctx_t * n = &t_g->nodes[k];
    if ( n->type->io && n->type->io->stop && !n->carried && !n->failed ) {

      return true;
    }
  }
  return false;
}

static void applyPending( void ) {

  if ( !m_pending || m_retired ) {

    return;  // nothing queued, or the previous swap is not collected yet (retry next tick)
  }
  // carry() copies node state that the io task writes (driver buffers, io phase): only while it is outside the graph.
  halCriticalEnter();
  m_swapWanted = true;
  bool busy    = m_ioBusy;
  halCriticalExit();
  if ( busy ) {

    return;  // retry next tick; the io task stays out from its next step on
  }
  graph_t * next = m_pending;
  graph_t * prev = m_active;
  m_pending      = NULL;
  transition( prev, next, m_pendingFresh );
  m_pendingFresh   = false;
  m_renamedFrom[0] = 0;
  halCriticalEnter();
  m_active        = next;
  m_retired       = prev;
  m_retireEpoch   = m_ioEpoch;
  m_retireBusy    = m_ioBusy;
  m_retireNeedsIo = needsIoStop( prev );
  m_swapWanted    = false;
  halCriticalExit();
  overridesBind( next );
}

// ---------------------------------------------------------------- tick

void runtimeTick( void ) {

  uint64_t t0 = halNowUs();
  runtimeLock();
  applyPending();
  overridesExpire( m_active, m_ticks );
  menuStep( m_active, halNowMs() );
  for ( uint16_t k = 0; m_active && k < m_active->count; ++k ) {

    node_ctx_t * n = &m_active->nodes[m_active->order[k]];
    n->tick        = m_ticks;
    if ( !n->failed && n->type->tick ) {

      n->type->tick( n );
    }
    if ( n->ovrOut ) {

      overridesApplyOutputs( n );
    }
  }
  for ( uint16_t k = 0; m_active && k < m_active->postCount; ++k ) {

    node_ctx_t * n = &m_active->nodes[m_active->post[k]];
    if ( !n->failed ) {

      n->type->post( n );
    }
  }
  m_ticks++;
  runtimeUnlock();
  m_tickUs    = (uint32_t)( halNowUs() - t0 );
  m_tickMaxUs = m_tickUs > m_tickMaxUs ? m_tickUs : m_tickMaxUs;
}

// ---------------------------------------------------------------- loading

// True if the node moves something or sends commands: the motor, the brush, an actuator driver, or a driver that
// commands its device (J40, code blocks), displays excepted, as the app's arm question names them.
static bool moves( const node_ctx_t * t_n ) {

  const cJSON * drv = jsonGet( t_n->entry->json, "driver" );
  if ( jsonGet( drv, "actuator" ) || ( cJSON_IsTrue( jsonGet( drv, "commands" ) ) && !jsonGet( drv, "display" ) ) ) {

    return true;
  }
  const cJSON * res;
  cJSON_ArrayForEach( res, t_n->desc->resources ) {

    if ( cJSON_IsString( res ) && ( 0 == strcmp( res->valuestring, "motor" ) || 0 == strcmp( res->valuestring, "brush" ) ) ) {

      return true;
    }
  }
  return false;
}

// True if t_new has a moving node that t_old (NULL: none) does not have under the same id and type.
static bool addsMover( const graph_t * t_old, const graph_t * t_new ) {

  for ( uint16_t k = 0; k < t_new->count; ++k ) {

    const node_ctx_t * n = &t_new->nodes[k];
    int                j = t_old ? graphFindNode( t_old, n->id ) : -1;
    if ( moves( n ) && ( j < 0 || 0 != strcmp( t_old->nodes[j].entry->type, n->entry->type ) ) ) {

      return true;
    }
  }
  return false;
}

static err_t load( config_t * t_cfg, bool t_fresh, problems_t * t_problems, uint32_t * t_gen ) {

  graph_t * g = NULL;
  if ( !validateConfig( t_cfg, t_problems ) ) {

    configFree( t_cfg );
    return ERR_INVALID_GRAPH;
  }
  err_t err = graphCompile( t_cfg, &g );
  if ( ERR_OK != err ) {

    logWrite( HAL_LOG_ERROR, "graph compile failed: %s", errName( err ) );
    configFree( t_cfg );
    return err;
  }
  runtimeLock();
  graph_t * replaced = m_pending;
  g->gen             = m_nextGen++;
  m_pending          = g;
  m_pendingFresh     = m_pendingFresh || t_fresh;
  // An armed preview was armed for what it had: a new module that moves or commands needs the question again. The
  // queued graph never ran, so the running one is what was armed.
  if ( safetyArmed() && addsMover( m_active, g ) ) {

    safetyArm( false );
  }
  uint32_t gen = g->gen;
  runtimeUnlock();
  graphFree( replaced );  // never became active: no hooks ran
  if ( t_gen ) {

    *t_gen = gen;
  }
  return ERR_OK;
}

err_t runtimeLoad( config_t * t_cfg, problems_t * t_problems, uint32_t * t_gen ) {

  return load( t_cfg, false, t_problems, t_gen );
}

void runtimeRenamed( const char * t_from, const char * t_to ) {

  runtimeLock();
  strCopy( m_renamedFrom, sizeof m_renamedFrom, t_from );
  strCopy( m_renamedTo, sizeof m_renamedTo, t_to );
  runtimeUnlock();
}

err_t runtimeLoadText( const char * t_text, size_t t_len, problems_t * t_problems, uint32_t * t_gen ) {

  return runtimeLoadTextAs( t_text, t_len, RUNTIME_CARRY, t_problems, t_gen );
}

err_t runtimeLoadTextAs( const char * t_text, size_t t_len, runtime_start_t t_start, problems_t * t_problems,
                         uint32_t * t_gen ) {

  problem_t  spare[1];
  problems_t local;
  if ( !t_problems ) {

    problemsInit( &local, spare, 1 );  // errors are counted even when the list is full
    t_problems = &local;
  }
  uint16_t   before = t_problems->errors;
  config_t * cfg    = configParse( t_text, t_len, t_problems );
  if ( cfg && t_problems->errors > before ) {

    configFree( cfg );  // format or limit errors found while parsing (validateConfig only counts its own)
    return ERR_INVALID_GRAPH;
  }
  return cfg ? load( cfg, RUNTIME_FRESH == t_start, t_problems, t_gen ) : ERR_INVALID_GRAPH;
}

char * runtimePrintLatest( uint32_t * t_gen ) {

  runtimeLock();
  const graph_t * g    = m_pending ? m_pending : m_active;
  char *          text = g ? configPrint( g->cfg ) : NULL;
  *t_gen               = g ? g->gen : 0;
  runtimeUnlock();
  return text;
}

void runtimeCollect( void ) {

  halCriticalEnter();
  bool      left = !m_retireBusy || m_ioEpoch != m_retireEpoch;
  graph_t * done = ( m_retired && !m_retireNeedsIo && left ) ? m_retired : NULL;
  if ( done ) {

    m_retired = NULL;
  }
  halCriticalExit();
  graphFree( done );
}

void runtimeShutdown( void ) {

  runtimeLock();
  for ( uint16_t k = 0; m_active && k < m_active->count; ++k ) {

    nodeStop( &m_active->nodes[k] );
  }
  graphFree( m_active );
  graphFree( m_pending );
  graphFree( m_retired );
  m_active        = NULL;
  m_pending       = NULL;
  m_retired       = NULL;
  m_retireNeedsIo  = false;
  m_swapWanted     = false;
  m_pendingFresh   = false;
  m_renamedFrom[0] = 0;
  overridesReset();
  runtimeUnlock();
}

// ---------------------------------------------------------------- live parameters

typedef struct {
  const param_desc_t * desc;
  param_val_t          value;
  char                 str[kExprTextMax + 1];
  int                  node;
  bool                 rebuild;
  bool                 unchanged;
  cJSON *              canonical;  // the value as stored in the document
} param_change_t;

// Checks a new value against the active graph (under the lock). ERR_OK with t_c filled, or an error.
static err_t paramPrepare( const char * t_node, const char * t_param, const cJSON * t_value, problems_t * t_problems,
                           param_change_t * t_c ) {

  char why[64];
  t_c->node = m_active ? graphFindNode( m_active, t_node ) : -1;
  int k     = t_c->node >= 0 ? paramIndex( m_active->nodes[t_c->node].desc, t_param ) : -1;
  if ( k < 0 ) {

    return ERR_NOT_FOUND;
  }
  node_ctx_t * n     = &m_active->nodes[t_c->node];
  t_c->desc          = &n->desc->params[k];
  t_c->value.strCap  = n->params[k].strCap;
  t_c->value.str     = t_c->value.strCap ? t_c->str : NULL;
  if ( !paramParse( t_c->desc, t_value, &t_c->value, why, sizeof why ) ) {

    problemSetWhere( problemsAdd( t_problems, SEV_ERROR, "param", "%s %s", jsonStr( t_c->desc->json, "name", t_param ), why ),
                     t_node, NULL, t_param );
    return ERR_INVALID_GRAPH;
  }
  uint8_t      code[kExprMaxCode];
  size_t       used;
  expr_error_t err;
  if ( PT_EXPR == t_c->desc->type && ERR_OK != paramCheckExpr( n->desc, t_c->value.str, code, sizeof code, &used, &err ) ) {

    problemSetWhere( problemsAdd( t_problems, SEV_ERROR, "expr", "%s (column %u)", err.msg, (unsigned)err.col ), t_node,
                     NULL, t_param );
    return ERR_INVALID_GRAPH;
  }
  t_c->unchanged = paramEqual( t_c->desc, &t_c->value, &n->params[k] );
  t_c->rebuild   = t_c->desc->rebuild && !t_c->unchanged;
  t_c->canonical = paramToJson( t_c->desc, &t_c->value );
  return ERR_OK;
}

// Applies a prepared non-structural change in place (under the lock); with t_doc also to the running document.
static void paramApply( param_change_t * t_c, bool t_doc ) {

  node_ctx_t * n = &m_active->nodes[t_c->node];
  int          k = (int)( t_c->desc - n->desc->params );
  paramCopy( &n->params[k], &t_c->value );
  if ( t_doc ) {

    configSetParam( m_active->cfg, (uint16_t)t_c->node, t_c->desc->id, t_c->canonical );
  }
  if ( n->type->param && !n->failed ) {

    err_t err = n->type->param( n, t_c->desc->id );
    if ( ERR_OK != err ) {

      nodeFail( n, errName( err ), "the new parameter value was refused" );
    }
  }
}

// True if a set value replaces this parameter of node t_node (it exists, fits and the running document pins it).
static bool setValueRuns( const char * t_node, const param_desc_t * t_d ) {

  bool          pinned = layersSettable( t_d ) && layersPinned( m_active->cfg, t_node, t_d->id );
  const cJSON * v      = pinned ? layersSetValue( t_node, t_d->id ) : NULL;
  char          str[kExprTextMax + 1];
  char          why[64];
  param_val_t   tmp = { .strCap = paramStrCap( t_d ) };
  tmp.str           = tmp.strCap ? str : NULL;
  return v && paramParse( t_d, v, &tmp, why, sizeof why );
}

// The running document's value of a parameter, as a prepared change (under the lock).
static err_t docValue( const char * t_node, const char * t_param, param_change_t * t_c ) {

  char why[64];
  t_c->node = m_active ? graphFindNode( m_active, t_node ) : -1;
  int k     = t_c->node >= 0 ? paramIndex( m_active->nodes[t_c->node].desc, t_param ) : -1;
  if ( k < 0 ) {

    return ERR_NOT_FOUND;
  }
  node_ctx_t * n    = &m_active->nodes[t_c->node];
  t_c->desc         = &n->desc->params[k];
  t_c->value.strCap = n->params[k].strCap;
  t_c->value.str    = t_c->value.strCap ? t_c->str : NULL;
  if ( !layersParam( &m_active->cfg->nodes[t_c->node], t_c->desc, false, &t_c->value, why, sizeof why ) ) {

    return ERR_INVALID_GRAPH;
  }
  t_c->unchanged = paramEqual( t_c->desc, &t_c->value, &n->params[k] );
  return ERR_OK;
}

err_t runtimeParamValue( const char * t_node, const char * t_param, const cJSON * t_value, problems_t * t_problems ) {

  param_change_t c;
  memset( &c, 0, sizeof c );
  runtimeLock();
  err_t err = ERR_BUSY;
  if ( !m_pending ) {

    err = t_value ? paramPrepare( t_node, t_param, t_value, t_problems, &c ) : docValue( t_node, t_param, &c );
  }
  if ( ERR_OK == err && ( !layersSettable( c.desc ) || ( t_value && !layersPinned( m_active->cfg, t_node, t_param ) ) ) ) {

    err = ERR_REFUSED;  // a set value runs only where the running document pins it, as when it is compiled
  }
  if ( ERR_OK == err && !c.unchanged ) {

    paramApply( &c, false );
  }
  runtimeUnlock();
  cJSON_Delete( c.canonical );
  return err;
}

err_t runtimeParam( const char * t_node, const char * t_param, const cJSON * t_value, problems_t * t_problems,
                    uint32_t * t_gen ) {

  param_change_t c;
  memset( &c, 0, sizeof c );
  runtimeLock();
  err_t      err = m_pending ? ERR_BUSY : paramPrepare( t_node, t_param, t_value, t_problems, &c );
  config_t * cfg = NULL;
  if ( ERR_OK == err && c.rebuild ) {

    cfg = configClone( m_active->cfg );  // structural: recompile a copy outside the lock
  }
  else if ( ERR_OK == err ) {

    if ( setValueRuns( t_node, c.desc ) ) {

      // A set value runs instead (layers.h): only the document's value changes, the running one stays.
      configSetParam( m_active->cfg, (uint16_t)c.node, t_param, c.canonical );
    }
    else if ( !c.unchanged ) {

      paramApply( &c, true );
    }
    *t_gen = m_active->gen;
  }
  runtimeUnlock();
  if ( cfg ) {

    configSetParam( cfg, (uint16_t)c.node, t_param, c.canonical );
    err = runtimeLoad( cfg, t_problems, t_gen );
  }
  else if ( ERR_OK == err && c.rebuild ) {

    err = ERR_NO_MEMORY;
  }
  cJSON_Delete( c.canonical );
  return err;
}

// ---------------------------------------------------------------- overrides

err_t runtimeOverrideSet( const char * t_port, const cJSON * t_value, uint32_t t_ttlMs ) {

  if ( t_ttlMs < 1 || t_ttlMs > kOverrideTtlMax ) {

    return ERR_BAD_ARGS;
  }
  runtimeLock();
  err_t err = overridesSet( m_active, t_port, t_value, m_ticks + ( t_ttlMs + kTickMs - 1 ) / kTickMs );
  runtimeUnlock();
  return err;
}

bool runtimeOverrideClear( const char * t_port ) {

  runtimeLock();
  bool cleared = overridesClear( m_active, t_port );
  runtimeUnlock();
  return cleared;
}

// ---------------------------------------------------------------- readers and io

const graph_t * runtimeGraph( void ) { return m_active; }

uint32_t runtimeGeneration( void ) { return m_active ? m_active->gen : 0; }

bool runtimeSwapPending( void ) { return NULL != m_pending; }

uint32_t runtimeTicks( void ) { return m_ticks; }

void runtimeTickStats( uint32_t * t_lastUs, uint32_t * t_maxUs ) {

  *t_lastUs = m_tickUs;
  *t_maxUs  = m_tickMaxUs;
}

void runtimeTickStatsReset( void ) { m_tickMaxUs = 0; }

graph_t * runtimeIoEnter( void ) {

  halCriticalEnter();
  m_ioBusy    = !m_swapWanted;
  graph_t * g = m_swapWanted ? NULL : m_active;
  halCriticalExit();
  return g;
}

void runtimeIoLeave( void ) {

  halCriticalEnter();
  m_ioBusy = false;
  m_ioEpoch++;
  halCriticalExit();
}

graph_t * runtimeIoRetired( void ) {

  halCriticalEnter();
  graph_t * g = m_retireNeedsIo ? m_retired : NULL;
  halCriticalExit();
  return g;
}

void runtimeIoRetiredDone( void ) { m_retireNeedsIo = false; }
