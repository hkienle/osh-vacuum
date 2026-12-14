// iosched.c – I/O node scheduling. A node starts in IO_PHASE_START: the start hook runs until it succeeds (retried
// every 1 s while the device does not answer, every 5 s after other failures). In IO_PHASE_RUN the poll hook runs
// every ioEveryMs and the write hook whenever ioWritePending is set, at most once per ioWriteMinMs; three failures
// in a row return the node to IO_PHASE_START as `missing` (or `error`). Hot plug: a node that has not talked to its
// device for kIoProbeMs is probed (address only), so an unplugged display or a slow sensor is noticed too. After a
// bus error polls and writes pause and the device is probed kIoCheckMs later. If it answers, the error was a glitch
// (a busy device, noise) and the node simply goes on: running init again would reset devices that keep state, such
// as the encoder's position. If it fails again the device was gone: the probe repeats, and once the device answers
// the start hook runs before anything else (a replugged device comes back powered up and uninitialised).
// Code blocks (M23 contract §2.10) run their calls as jobs on another task: start, poll and write may return
// ERR_PENDING, then the node is busy (ioBusy) and the same hook is called again each step until it has a result; only
// safe (hold) and stop (retire) run meanwhile, and neither waits for a job.
#include "graph/iosched.h"

#include <stdio.h>
#include <string.h>

#include "graph/catalog.h"
#include "graph/runtime.h"
#include "hal/hal.h"
#include "services/i2cbus.h"
#include "services/safety.h"
#include "services/spibus.h"
#include "services/uartport.h"

static uint32_t      m_busGen;      // generation whose bus settings (speed, multiplexer) are applied
static bool          m_restartAll;  // the bus lost power: start every I/O node again
static volatile bool m_allHeld = true;  // every actuator of the last pass held or not started

static bool due( uint32_t t_now, uint32_t t_at ) { return (int32_t)( t_now - t_at ) >= 0; }

// State changes are read by telemetry under the runtime lock.
static void setState( node_ctx_t * t_n, node_state_t t_state, const node_err_t * t_err ) {

  runtimeLock();
  nodeSetState( t_n, t_state, t_err );
  runtimeUnlock();
}

static void clearErr( node_ctx_t * t_n ) { memset( &t_n->ioErr, 0, sizeof t_n->ioErr ); }

static void hookFailed( node_ctx_t * t_n, err_t t_err, const char * t_seq ) {

  if ( !t_n->ioErr.code[0] ) {

    strCopy( t_n->ioErr.seq, sizeof t_n->ioErr.seq, t_seq );
    strCopy( t_n->ioErr.code, sizeof t_n->ioErr.code, ERR_NACK == t_err ? "nack" : "bus" );
    strCopy( t_n->ioErr.msg, sizeof t_n->ioErr.msg, errName( t_err ) );
  }
}

static bool isActuator( const node_ctx_t * t_n ) { return t_n->type->io->actuator && t_n->type->io->actuator( t_n ); }

static bool isTrap( err_t t_err ) { return ERR_TRAP == t_err || ERR_BUDGET == t_err; }

// A hook refused because the actuator is held: by the node's hold, or by one that began while the hook ran (a
// declarative run looks at the hold before every op and ends at once, before holdActuator has seen it).
static bool refusedByHold( const node_ctx_t * t_n, err_t t_err ) {

  return ERR_REFUSED == t_err && ( t_n->ioHeld || ( isActuator( t_n ) && safetyActuatorsHeld() ) );
}

// The hold begins (proposal §2.5): the safe bytes once if the device may have been sent anything since it was last
// held (t_safe), then state `disarmed`.
static void beginHold( node_ctx_t * t_n, uint32_t t_now, bool t_safe ) {

  t_n->ioHeld      = true;
  t_n->ioHeldQuiet = false;
  t_n->ioNextMs    = t_now;  // the next poll shows at once whether reads go on
  if ( t_safe && t_n->type->io->safe ) {

    t_n->type->io->safe( t_n );
  }
  setState( t_n, NODE_DISARMED, NULL );
}

// A code block trapped or ran out of budget (M23 contract §2.10): handled at once, without counting towards
// kIoMaxFails. The instance is dead, so an actuator gets the host's safe bytes only; a new instance starts after
// kIoRetryErrorMs. After kIoMaxTraps in a row the node stays off until the next graph swap.
static void trapped( node_ctx_t * t_n, uint32_t t_now ) {

  node_err_t * e = &t_n->ioErr;
  if ( isActuator( t_n ) && t_n->type->io->safe ) {

    t_n->type->io->safe( t_n );
  }
  t_n->ioPhase  = IO_PHASE_START;
  t_n->ioFails  = 0;
  t_n->ioCheck  = false;
  t_n->ioNextMs = t_now + kIoRetryErrorMs;
  t_n->periodMs = 0;
  if ( ++t_n->ioTraps >= kIoMaxTraps ) {

    char why[sizeof e->msg];
    // A long op path and message are cut to fit; checking the length tells GCC the cut is expected.
    if ( snprintf( why, sizeof why, "%s: %s, %d times in a row", e->op[0] ? e->op : e->seq, e->msg, (int)kIoMaxTraps ) >=
         (int)sizeof why ) {

      why[sizeof why - 1] = '\0';
    }
    strCopy( e->code, sizeof e->code, "stopped" );
    strCopy( e->msg, sizeof e->msg, why );
    t_n->ioOff = true;
  }
  setState( t_n, NODE_ERROR, e );
}

static void startNode( node_ctx_t * t_n, uint32_t t_now ) {

  if ( IO_BUSY_START != t_n->ioBusy ) {

    clearErr( t_n );  // a resumed hook keeps what it has filled in so far
  }
  err_t err = t_n->type->io->start ? t_n->type->io->start( t_n ) : ERR_OK;
  if ( ERR_PENDING == err ) {

    t_n->ioBusy = IO_BUSY_START;
    return;
  }
  t_n->ioBusy = IO_BUSY_NONE;
  if ( ERR_OK == err ) {

    t_n->ioPhase      = IO_PHASE_RUN;
    t_n->ioFails      = 0;
    t_n->ioCheck      = false;
    t_n->ioReinit     = false;
    t_n->ioProbeMs    = t_now + kIoProbeMs;
    t_n->ioNextMs     = t_now;
    t_n->ioLastPollMs = t_now - t_n->ioEveryMs;  // the first poll runs now and reports the nominal period
    setState( t_n, t_n->ioHeld ? NODE_DISARMED : NODE_OK, NULL );  // a start that was pending when the hold began
    return;
  }
  if ( refusedByHold( t_n, err ) ) {

    clearErr( t_n );  // the hook filled in why it failed; while held that is not an error
    if ( !t_n->ioHeld ) {

      beginHold( t_n, t_now, true );  // the hold began during the start: the device may be half set up
    }
    t_n->ioNextMs = t_now;  // its init would have sent while held: it starts again when the hold ends, no error
    return;
  }
  if ( isTrap( err ) ) {

    trapped( t_n, t_now );
    return;
  }
  hookFailed( t_n, err, "node" );
  if ( isActuator( t_n ) && t_n->type->io->safe ) {

    t_n->type->io->safe( t_n );  // the start may have stopped part-way: hold the device until a start succeeds
  }
  bool missing  = errIsBus( err );  // no answer, or no bus (3V3_EXT off): retried every second
  t_n->ioNextMs = t_now + ( missing ? kIoRetryMissingMs : kIoRetryErrorMs );
  setState( t_n, missing ? NODE_MISSING : NODE_ERROR, &t_n->ioErr );
}

// Re-check period after a failure that may mean "unplugged": the poll period, at most kIoProbeMs.
static uint32_t recheckMs( const node_ctx_t * t_n ) {

  return t_n->ioEveryMs && t_n->ioEveryMs < kIoProbeMs ? t_n->ioEveryMs : kIoProbeMs;
}

// The device answered: the next idle probe moves on; if it had been gone, the start hook runs first.
static void seen( node_ctx_t * t_n, uint32_t t_now ) {

  t_n->ioProbeMs = t_now + kIoProbeMs;
  t_n->ioCheck   = false;
  if ( t_n->ioReinit ) {

    t_n->ioReinit  = false;
    t_n->ioRestart = true;
  }
}

// A failed poll, write or probe: after kIoMaxFails in a row the node starts over.
static void runFailed( node_ctx_t * t_n, err_t t_err, uint32_t t_now, const char * t_seq ) {

  hookFailed( t_n, t_err, t_seq );
  if ( errIsBus( t_err ) ) {

    t_n->ioReinit  = t_n->ioReinit || t_n->ioCheck;  // a second error in a row: the device was gone
    t_n->ioCheck   = true;
    t_n->ioProbeMs = t_now + ( t_n->ioReinit ? recheckMs( t_n ) : kIoCheckMs );
  }
  if ( ++t_n->ioFails < kIoMaxFails ) {

    return;
  }
  bool missing   = errIsBus( t_err );
  if ( isActuator( t_n ) && t_n->type->io->safe ) {

    t_n->type->io->safe( t_n );  // whatever it was doing may be half done: hold it while it starts over
  }
  t_n->ioPhase   = IO_PHASE_START;
  t_n->ioFails   = 0;
  t_n->ioNextMs  = t_now + ( missing ? kIoRetryMissingMs : kIoRetryErrorMs );
  t_n->periodMs  = 0;
  setState( t_n, missing ? NODE_MISSING : NODE_ERROR, &t_n->ioErr );
}

static void pollNode( node_ctx_t * t_n, uint32_t t_now ) {

  if ( IO_BUSY_POLL != t_n->ioBusy ) {

    clearErr( t_n );
  }
  err_t err = t_n->type->io->poll( t_n );
  if ( ERR_PENDING == err ) {

    t_n->ioBusy = IO_BUSY_POLL;
    return;
  }
  t_n->ioBusy = IO_BUSY_NONE;
  if ( refusedByHold( t_n, err ) ) {

    if ( t_n->ioHeld ) {

      t_n->ioHeldQuiet = true;  // a held actuator whose poll sends: nothing more until the hold ends
    }
    else {

      beginHold( t_n, t_now, true );  // the hold began during the poll
    }
    return;
  }
  if ( isTrap( err ) ) {

    trapped( t_n, t_now );
    return;
  }
  if ( ERR_OK != err ) {

    runFailed( t_n, err, t_now, "node" );
    if ( IO_PHASE_RUN == t_n->ioPhase ) {

      t_n->ioNextMs = t_now + t_n->ioEveryMs;
    }
    return;
  }
  uint32_t period   = t_now - t_n->ioLastPollMs;
  t_n->periodMs     = (uint16_t)( period > 0xFFFF ? 0xFFFF : period );
  t_n->ioLastPollMs = t_now;
  t_n->ioFails      = 0;
  t_n->ioTraps      = 0;
  seen( t_n, t_now );
  t_n->ioNextMs += t_n->ioEveryMs;
  if ( due( t_now, t_n->ioNextMs ) ) {

    t_n->ioNextMs = t_now + t_n->ioEveryMs;  // fell behind: no catch-up burst
  }
}

static void writeNode( node_ctx_t * t_n, uint32_t t_now ) {

  if ( IO_BUSY_WRITE != t_n->ioBusy ) {

    bool never = 0 == t_n->ioLastWriteMs;
    if ( !never && !due( t_now, t_n->ioLastWriteMs + t_n->ioWriteMinMs ) ) {

      return;
    }
    t_n->ioWritePending = false;
    t_n->ioLastWriteMs  = t_now ? t_now : 1;
    clearErr( t_n );
  }
  err_t err = t_n->type->io->write( t_n );
  if ( ERR_PENDING == err ) {

    t_n->ioBusy = IO_BUSY_WRITE;
    return;
  }
  t_n->ioBusy = IO_BUSY_NONE;
  if ( refusedByHold( t_n, err ) ) {

    if ( !t_n->ioHeld ) {

      beginHold( t_n, t_now, true );  // the hold began during the write
    }
    return;  // the start after the hold writes the inputs again
  }
  if ( isTrap( err ) ) {

    trapped( t_n, t_now );
    return;
  }
  if ( ERR_OK != err ) {

    runFailed( t_n, err, t_now, "node" );
    return;
  }
  if ( 0 == t_n->ioEveryMs ) {

    t_n->ioFails = 0;  // nodes without polling count successful writes instead
  }
  seen( t_n, t_now );
}

static void probeNode( node_ctx_t * t_n, uint32_t t_now ) {

  clearErr( t_n );
  err_t err = t_n->type->io->probe( t_n );
  if ( ERR_OK == err ) {

    seen( t_n, t_now );
    return;
  }
  runFailed( t_n, err, t_now, "probe" );
}

// Calls the hook the node waits for again (it returned ERR_PENDING before).
static void resume( node_ctx_t * t_n, uint32_t t_now ) {

  switch ( t_n->ioBusy ) {

    case IO_BUSY_START: startNode( t_n, t_now ); break;
    case IO_BUSY_POLL: pollNode( t_n, t_now ); break;
    case IO_BUSY_WRITE: writeNode( t_n, t_now ); break;
    default: t_n->ioBusy = IO_BUSY_NONE; break;
  }
}

// Actuators (proposal §2.5): while safetyActuatorsHeld() a started actuator gets its safe bytes once and stays in
// state `disarmed`: no start, write or probe. Its poll goes on as long as it only reads, so sensor values stay live;
// the first poll that would send (refused by the interpreter) ends that until the hold is over. Then the node starts
// again (init, then a write with the current inputs), since the device may have been reset or moved meanwhile.
// A code block whose hook is pending gets its safe bytes too, and its hook finishes (the job refuses what sends).
// A node waiting in IO_PHASE_START gets none here: it never started, or its failed or refused start sent them.
// True while held.
static bool holdActuator( node_ctx_t * t_n, uint32_t t_now ) {

  const node_io_t * io = t_n->type->io;
  if ( !safetyActuatorsHeld() ) {

    if ( t_n->ioHeld ) {

      t_n->ioHeld      = false;
      t_n->ioHeldQuiet = false;
      t_n->ioRestart   = true;
    }
    return false;
  }
  if ( !t_n->ioHeld ) {

    beginHold( t_n, t_now, IO_PHASE_RUN == t_n->ioPhase || IO_BUSY_NONE != t_n->ioBusy );
  }
  if ( IO_BUSY_NONE != t_n->ioBusy ) {

    resume( t_n, t_now );
    return true;
  }
  if ( !t_n->ioHeldQuiet && IO_PHASE_RUN == t_n->ioPhase && !t_n->ioCheck && t_n->ioEveryMs && io->poll &&
       due( t_now, t_n->ioNextMs ) ) {

    pollNode( t_n, t_now );
  }
  return true;
}

static void stepNode( node_ctx_t * t_n, uint32_t t_now ) {

  const node_io_t * io = t_n->type->io;
  if ( t_n->ioOff ) {

    return;  // stopped after kIoMaxTraps: nothing runs until the next graph swap
  }
  if ( isActuator( t_n ) && holdActuator( t_n, t_now ) ) {

    return;
  }
  if ( IO_BUSY_NONE != t_n->ioBusy ) {

    resume( t_n, t_now );  // nothing else runs while a hook waits for its job
    return;
  }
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
  if ( io->probe && t_n->ioCheck ) {

    if ( due( t_now, t_n->ioProbeMs ) ) {

      probeNode( t_n, t_now );
    }
    return;  // polls and writes wait until the device answers (and, if it was gone, has been started again)
  }
  if ( t_n->ioWritePending && io->write ) {

    writeNode( t_n, t_now );
  }
  if ( IO_BUSY_NONE == t_n->ioBusy && IO_PHASE_RUN == t_n->ioPhase && t_n->ioEveryMs && io->poll &&
       due( t_now, t_n->ioNextMs ) ) {

    pollNode( t_n, t_now );
  }
  if ( IO_BUSY_NONE == t_n->ioBusy && io->probe && IO_PHASE_RUN == t_n->ioPhase && !t_n->ioCheck && !t_n->ioHeld &&
       due( t_now, t_n->ioProbeMs ) ) {

    probeNode( t_n, t_now );
  }
}

// Stop hooks of the nodes that left the running graph: started ones, and code blocks that wait for a job or hold a
// pool entry (their stop queues the STOP job behind whatever is pending, and never blocks).
static void stopRetired( void ) {

  graph_t * g = runtimeIoRetired();
  if ( !g ) {

    return;
  }
  for ( uint16_t k = 0; k < g->count; ++k ) {

    node_ctx_t * n     = &g->nodes[k];
    bool         holds = IO_PHASE_RUN == n->ioPhase || IO_BUSY_NONE != n->ioBusy || n->ioClaim;
    if ( n->type->io && n->type->io->stop && !n->carried && !n->failed && holds ) {

      n->type->io->stop( n );
      n->ioPhase = IO_PHASE_START;
      n->ioBusy  = IO_BUSY_NONE;
      n->ioClaim = false;
    }
  }
  runtimeIoRetiredDone();
}

// Applies the bus settings of a newly active configuration before its nodes start: the Qwiic clock (the configured
// one, lowered to the slowest device in the graph) and multiplexer; on J40 the UART goes back to the console and the
// SPI pins float unless a node claims them (its start opens them again).
static void configureBus( const graph_t * t_g ) {

  if ( !t_g || t_g->gen == m_busGen ) {

    return;
  }
  uint32_t hz   = t_g->cfg->i2cSpeed ? t_g->cfg->i2cSpeed : 400000u;
  bool     uart = false, spi = false;
  for ( uint16_t k = 0; k < t_g->count; ++k ) {

    const node_ctx_t * n   = &t_g->nodes[k];
    uint32_t           max = n->entry->busMaxHz;
    hz                     = max && max < hz ? max : hz;
    for ( uint8_t r = 0; r < n->resCount; ++r ) {

      uart = uart || 0 == strcmp( n->res[r], "uart:j40" );
      spi  = spi || 0 == strncmp( n->res[r], "spi:", 4 );
    }
  }
  if ( !uart ) {

    uartportClose();
  }
  if ( !spi ) {

    spibusRelease();
  }
  m_busGen = t_g->gen;
  i2cbusConfigure( hz, t_g->cfg->mux );
}

void ioschedReset( void ) {

  m_busGen     = 0;
  m_restartAll = false;
  m_allHeld    = true;
}

void ioschedRestartAll( void ) {

  m_busGen     = 0;  // the multiplexer forgot its channel too
  m_restartAll = true;
}

void ioschedStep( void ) {

  stopRetired();
  graph_t * g = runtimeIoEnter();
  configureBus( g );
  uint32_t now     = halNowMs();
  bool     allHeld = true;
  for ( uint16_t k = 0; g && k < g->count; ++k ) {

    node_ctx_t * n = &g->nodes[k];
    if ( n->type->io && !n->failed ) {

      if ( m_restartAll ) n->ioRestart = true;  // never write false: a param hook may set it meanwhile
      stepNode( n, now );
      allHeld = allHeld && ( !isActuator( n ) || n->ioHeld || IO_PHASE_START == n->ioPhase );
    }
  }
  m_allHeld    = allHeld;
  m_restartAll = m_restartAll && !g;  // keep the request until a graph has seen it
  runtimeIoLeave();
}

bool ioschedActuatorsHeld( void ) { return m_allHeld; }
