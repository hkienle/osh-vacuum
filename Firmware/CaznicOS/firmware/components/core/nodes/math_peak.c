// math_peak.c – Peak hold (proposal §4.2, Expert): the highest (or lowest) value since the last reset, e.g. the
// maximum current of the last run. Invalid inputs are skipped; before the first valid one the result is invalid.
#include <math.h>

#include "nodes/nodes.h"

enum { IN_VALUE, IN_RESET };
enum { OUT_PEAK };

typedef struct {
  bool  known;
  bool  lastReset;
  float peak;
} peak_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Peak hold",
  "category": "math",
  "expert": true,
  "summary": "The highest or lowest value since the last reset, e.g. the maximum current of a run.",
  "search": [ "peak", "spitze", "max", "maximum", "min", "minimum", "hold", "halten", "record", "highest", "lowest" ],
  "inputs": [
    { "id": "value", "name": "Value", "type": "num" },
    { "id": "reset", "name": "Reset", "type": "bool", "info": "Turning on starts again from the current value." }
  ],
  "outputs": [ { "id": "peak", "name": "Peak", "type": "num" } ],
  "params": [ { "id": "mode", "name": "Keep", "type": "enum", "default": "max", "options": [ { "v": "max", "label": "Highest" }, { "v": "min", "label": "Lowest" } ] } ]
} );

static void peakTick( node_ctx_t * t_n ) {

  peak_state_t * st    = t_n->state;
  bool           reset = inBool( t_n, IN_RESET );
  if ( reset && !st->lastReset ) {

    st->known = false;
  }
  st->lastReset = reset;
  float v       = inNum( t_n, IN_VALUE );
  if ( !isnan( v ) ) {

    bool high = !paramIs( t_n, "mode", "min" );
    if ( !st->known || ( high ? v > st->peak : v < st->peak ) ) {

      st->peak = v;
    }
    st->known = true;
  }
  if ( st->known ) {

    outNum( t_n, OUT_PEAK, st->peak );
  } else {

    outInvalid( t_n, OUT_PEAK );
  }
}

const node_type_t g_node_peak = {
  .type       = "peak",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( peak_state_t ),
  .tick       = peakTick,
};
