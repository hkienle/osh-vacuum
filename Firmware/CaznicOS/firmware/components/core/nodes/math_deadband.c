// math_deadband.c – Deadband: the output follows only when the input moved more than `width` away from it
// (PLAN §4.5 Math), which calms noisy sliders. Invalid input gives an invalid output.
#include <math.h>

#include "nodes/nodes.h"

enum { IN_IN };
enum { OUT_OUT };

typedef struct {
  float y;
  bool  started;
} deadband_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Deadband",
  "category": "math",
  "summary": "Ignores small changes, e.g. the jitter of a slider.",
  "search": [ "deadband", "totzone", "dead zone", "noise", "rauschen", "threshold" ],
  "inputs": [ { "id": "in", "name": "In", "type": "num" } ],
  "outputs": [ { "id": "out", "name": "Out", "type": "num" } ],
  "params": [ { "id": "width", "name": "Width", "type": "num", "default": 1, "min": 0 } ]
} );

static void deadbandTick( node_ctx_t * t_n ) {

  deadband_state_t * st = t_n->state;
  float              x  = inNum( t_n, IN_IN );
  if ( isnan( x ) ) {

    outInvalid( t_n, OUT_OUT );
    return;
  }
  if ( !st->started || fabsf( x - st->y ) > paramNum( t_n, "width" ) ) {

    st->y       = x;
    st->started = true;
  }
  outNum( t_n, OUT_OUT, st->y );
}

const node_type_t g_node_deadband = {
  .type       = "deadband",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( deadband_state_t ),
  .tick       = deadbandTick,
};
