// iosched.c – I/O node scheduling. A node starts in IO_PHASE_START: the start hook runs until it succeeds (retried
// every 1 s while the device does not answer, every 5 s after other failures). In IO_PHASE_RUN the poll hook runs
// every ioEveryMs and the write hook whenever ioWritePending is set, at most once per ioWriteMinMs; three failures
// in a row return the node to IO_PHASE_START as `missing` (or `error`).
#include "graph/iosched.h"

#include <string.h>

#include "graph/catalog.h"
#include "graph/runtime.h"
#include "hal/hal.h"
#include "services/i2cbus.h"

static uint32_t m_busGen;      // generation whose bus settings (speed, multiplexer) are applied
static bool     m_restartAll;  // the bus lost power: start every I/O node again

static bool due( uint32_t t_now, uint32_t t_at ) { return (int32_t)( t_now - t_at ) >= 0; }

// State changes are read by telemetry under the runtime lock.
static void setState( node_ctx_t * t_n, node_state_t t_state, const node_err_t * t_err ) {

  runtimeLock();
  nodeSetState( t_n, t_state, t_err );
  runtimeUnlock();
}

static void clearErr( node_ctx_t * t_n ) { memset( &t_n->ioErr, 0, sizeof t_n->ioErr ); }

static void hookFailed( node_ctx_t * t_n, err_t t_err ) {

  if ( !t_n->ioErr.code[0] ) {

    strCopy( t_n->ioErr.seq, sizeof t_n->ioErr.seq, "node" );
    strCopy( t_n->ioErr.code, sizeof t_n->ioErr.code, ERR_NACK == t_err ? "nack" : "bus" );
    strCopy( t_n->ioErr.msg, sizeof t_n->ioErr.msg, errName( t_err ) );
  }
}

static void startNode( node_ctx_t * t_n, uint32_t t_now ) {

  clearErr( t_n );
  err_t err = t_n->type->io->start ? t_n->type->io->start( t_n ) : ERR_OK;
  if ( ERR_OK == err ) {

    t_n->ioPhase      = IO_PHASE_RUN;
    t_n->ioFails      = 0;
    t_n->ioNextMs     = t_now;
    t_n->ioLastPollMs = t_now - t_n->ioEveryMs;  // the first poll runs now and reports the nominal period
    setState( t_n, NODE_OK, NULL );
    return;
  }
  hookFailed( t_n, err );
  bool missing  = errIsBus( err );  // no answer, or no bus (3V3_EXT off): retried every second
  t_n->ioNextMs = t_now + ( missing ? kIoRetryMissingMs : kIoRetryErrorMs );
  setState( t_n, missing ? NODE_MISSING : NODE_ERROR, &t_n->ioErr );
}

// A failed poll or write: after kIoMaxFails in a row the node starts over.
static void runFailed( node_ctx_t * t_n, err_t t_err, uint32_t t_now ) {

  hookFailed( t_n, t_err );
  if ( ++t_n->ioFails < kIoMaxFails ) {

    return;
  }
  bool missing   = errIsBus( t_err );
  t_n->ioPhase   = IO_PHASE_START;
  t_n->ioFails   = 0;
  t_n->ioNextMs  = t_now + ( missing ? kIoRetryMissingMs : kIoRetryErrorMs );
  t_n->periodMs  = 0;
  setState( t_n, missing ? NODE_MISSING : NODE_ERROR, &t_n->ioErr );
}

static void pollNode( node_ctx_t * t_n, uint32_t t_now ) {

  clearErr( t_n );
  err_t err = t_n->type->io->poll( t_n );
  if ( ERR_OK != err ) {

    runFailed( t_n, err, t_now );
    if ( IO_PHASE_RUN == t_n->ioPhase ) {

      t_n->ioNextMs = t_now + t_n->ioEveryMs;
    }
    return;
  }
  uint32_t period   = t_now - t_n->ioLastPollMs;
  t_n->periodMs     = (uint16_t)( period > 0xFFFF ? 0xFFFF : period );
  t_n->ioLastPollMs = t_now;
  t_n->ioFails      = 0;
  t_n->ioNextMs += t_n->ioEveryMs;
  if ( due( t_now, t_n->ioNextMs ) ) {

    t_n->ioNextMs = t_now + t_n->ioEveryMs;  // fell behind: no catch-up burst
  }
}

static void writeNode( node_ctx_t * t_n, uint32_t t_now ) {

  bool never = 0 == t_n->ioLastWriteMs;
  if ( !never && !due( t_now, t_n->ioLastWriteMs + t_n->ioWriteMinMs ) ) {

    return;
  }
  t_n->ioWritePending = false;
  t_n->ioLastWriteMs  = t_now ? t_now : 1;
  clearErr( t_n );
  err_t err = t_n->type->io->write( t_n );
  if ( ERR_OK != err ) {

    runFailed( t_n, err, t_now );
  }
  else if ( 0 == t_n->ioEveryMs ) {

    t_n->ioFails = 0;  // nodes without polling count successful writes instead
  }
}

static void stepNode( node_ctx_t * t_n, uint32_t t_now ) {

  const node_io_t * io = t_n->type->io;
  if ( t_n->ioRestart ) {

    t_n->ioRestart = false;
    t_n->ioPhase   = IO_PHASE_START;
    t_n->ioNextMs  = t_now;
  }
  if ( IO_PHASE_START == t_n->ioPhase ) {

    if ( due( t_now, t_n->ioNextMs ) ) {

      startNode( t_n, t_now );
    }
    return;
  }
  if ( t_n->ioWritePending && io->write ) {

    writeNode( t_n, t_now );
  }
  if ( IO_PHASE_RUN == t_n->ioPhase && t_n->ioEveryMs && io->poll && due( t_now, t_n->ioNextMs ) ) {

    pollNode( t_n, t_now );
  }
}

// Stop hooks of the nodes that left the running graph (started ones only).
static void stopRetired( void ) {

  graph_t * g = runtimeIoRetired();
  if ( !g ) {

    return;
  }
  for ( uint16_t k = 0; k < g->count; ++k ) {

    node_ctx_t * n = &g->nodes[k];
    if ( n->type->io && n->type->io->stop && !n->carried && !n->failed && IO_PHASE_RUN == n->ioPhase ) {

      n->type->io->stop( n );
      n->ioPhase = IO_PHASE_START;
    }
  }
  runtimeIoRetiredDone();
}

// Applies the Qwiic bus settings of a newly active configuration before its nodes start: the configured clock,
// lowered to the slowest device in the graph, and the multiplexer.
static void configureBus( const graph_t * t_g ) {

  if ( !t_g || t_g->gen == m_busGen ) {

    return;
  }
  uint32_t hz = t_g->cfg->i2cSpeed ? t_g->cfg->i2cSpeed : 400000u;
  for ( uint16_t k = 0; k < t_g->count; ++k ) {

    uint32_t max = t_g->nodes[k].entry->busMaxHz;
    hz           = max && max < hz ? max : hz;
  }
  m_busGen = t_g->gen;
  i2cbusConfigure( hz, t_g->cfg->mux );
}

void ioschedReset( void ) {

  m_busGen     = 0;
  m_restartAll = false;
}

void ioschedRestartAll( void ) {

  m_busGen     = 0;  // the multiplexer forgot its channel too
  m_restartAll = true;
}

void ioschedStep( void ) {

  stopRetired();
  graph_t * g = runtimeIoEnter();
  configureBus( g );
  uint32_t now = halNowMs();
  for ( uint16_t k = 0; g && k < g->count; ++k ) {

    node_ctx_t * n = &g->nodes[k];
    if ( n->type->io && !n->failed ) {

      n->ioRestart = n->ioRestart || m_restartAll;
      stepNode( n, now );
    }
  }
  m_restartAll = m_restartAll && !g;  // keep the request until a graph has seen it
  runtimeIoLeave();
}
