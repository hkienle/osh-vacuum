// time_timer.c – Timer (proposal §4.2): counts seconds while Run is on: the current run (from 0 at each start, held
// after it stops) and the total since the last reset, e.g. for a filter-change reminder. With Keep (default) the total
// survives switching off: it is kept every full minute, when a run stops and on reset (services/remember.h).
#include <math.h>

#include "nodes/nodes.h"
#include "services/remember.h"

enum { IN_RUN, IN_RESET };
enum { kTicksPerS = 1000 / kTickMs, kTicksPerMin = 60 * kTicksPerS };
enum { OUT_RUN, OUT_TOTAL, OUT_HOURS, OUT_RUNNING };

typedef struct {
  char     cfg[kCfgIdMax + 1];
  bool     running;
  bool     lastReset;
  uint32_t runTicks;    // ticks of the current or last run
  uint32_t totalTicks;  // ticks since the last reset (497 days)
  uint32_t keptTicks;   // the total last kept
} timer_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Timer",
  "category": "time",
  "summary": "Counts the time while something runs: this run and the total, e.g. for a filter-change reminder.",
  "search": [ "timer", "time", "zeit", "stopwatch", "stoppuhr", "hours", "stunden", "running time", "laufzeit", "betriebsstunden", "counter" ],
  "inputs": [
    { "id": "run", "name": "Run", "type": "bool" },
    { "id": "reset", "name": "Reset", "type": "bool", "info": "Turning on sets this run and the total to 0." }
  ],
  "outputs": [
    { "id": "run_s", "name": "This run", "type": "num", "unit": "s", "decimals": 0 },
    { "id": "total_s", "name": "Total", "type": "num", "unit": "s", "decimals": 0 },
    { "id": "total_h", "name": "Total hours", "type": "num", "unit": "h", "decimals": 2 },
    { "id": "running", "name": "Running", "type": "bool", "expert": true }
  ],
  "params": [ { "id": "keep", "name": "Keep the total", "type": "bool", "default": true, "info": "The total survives switching off (stored every full minute and when a run stops)." } ]
} );

static void keep( node_ctx_t * t_n, timer_state_t * t_st ) {

  if ( paramBool( t_n, "keep" ) && t_st->keptTicks != t_st->totalTicks ) {

    t_st->keptTicks = t_st->totalTicks;
    nodeKept( t_n, rememberPut( t_n->cfgId, t_n->id, (float)t_st->totalTicks / kTicksPerS ) );
  }
}

static void load( node_ctx_t * t_n, timer_state_t * t_st ) {

  float total = 0;
  bool  kept  = paramBool( t_n, "keep" ) && rememberGet( t_n->cfgId, t_n->id, &total ) && total > 0;
  // At most 4e9 ticks (463 days): fits uint32_t, and no 32-bit long is involved (lroundf would overflow on the device).
  t_st->totalTicks = kept ? (uint32_t)( fminf( total, 4e7f ) * kTicksPerS + 0.5f ) : 0;
  t_st->keptTicks  = t_st->totalTicks;
  t_st->runTicks   = 0;
}

static err_t timerInit( node_ctx_t * t_n ) {

  timer_state_t * st = t_n->state;
  nodeNewConfig( st->cfg, t_n );
  load( t_n, st );
  return ERR_OK;
}

// The node leaves (another configuration, a fresh start of this one, or it was removed): the seconds since the last
// full minute are kept under its own configuration, so a new start loses nothing.
static void timerDeinit( node_ctx_t * t_n ) { keep( t_n, t_n->state ); }

static void timerTick( node_ctx_t * t_n ) {

  timer_state_t * st = t_n->state;
  if ( nodeNewConfig( st->cfg, t_n ) ) {

    load( t_n, st );
  }
  bool reset = inBool( t_n, IN_RESET );
  if ( reset && !st->lastReset ) {

    st->runTicks   = 0;
    st->totalTicks = 0;
    keep( t_n, st );
  }
  st->lastReset = reset;
  bool run      = inBool( t_n, IN_RUN );
  if ( run && !st->running ) {

    st->runTicks = 0;
  }
  if ( run ) {

    st->runTicks++;
    st->totalTicks++;
    if ( st->totalTicks / kTicksPerMin != st->keptTicks / kTicksPerMin ) {  // a full minute

      keep( t_n, st );
    }
  } else if ( st->running ) {

    keep( t_n, st );
  }
  st->running = run;
  outNum( t_n, OUT_RUN, (float)st->runTicks / kTicksPerS );
  outNum( t_n, OUT_TOTAL, (float)st->totalTicks / kTicksPerS );
  outNum( t_n, OUT_HOURS, (float)st->totalTicks / ( 3600.0f * kTicksPerS ) );
  outBool( t_n, OUT_RUNNING, run );
}

const node_type_t g_node_timer = {
  .type       = "timer",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( timer_state_t ),
  .init       = timerInit,
  .tick       = timerTick,
  .deinit     = timerDeinit,
};
