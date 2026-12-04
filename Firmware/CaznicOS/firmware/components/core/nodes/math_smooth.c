// math_smooth.c – Smooth: first-order low-pass with time constant time_ms (PLAN §4.5 Math). The first valid sample
// is taken as is. Invalid input holds the last output for up to 500 ms, then the output becomes invalid.
#include <math.h>

#include "nodes/nodes.h"

enum { IN_IN };
enum { OUT_OUT };
enum { kHoldMs = 500 };

typedef struct {
  float    y;
  bool     valid;
  uint32_t lastValidMs;
} smooth_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Smooth",
  "category": "math",
  "summary": "Evens out a jumpy number, e.g. a noisy sensor.",
  "search": [ "smooth", "glätten", "filter", "average", "mittelwert", "noise", "rauschen", "low pass", "tiefpass" ],
  "info": "Larger times give a calmer but slower result. A short dropout of the input is bridged for half a second.",
  "inputs": [ { "id": "in", "name": "In", "type": "num" } ],
  "outputs": [ { "id": "out", "name": "Out", "type": "num" } ],
  "params": [ { "id": "time_ms", "name": "Smoothing time", "type": "num", "default": 200, "min": 0, "max": 60000, "unit": "ms" } ]
} );

static void smoothTick( node_ctx_t * t_n ) {

  smooth_state_t * st  = t_n->state;
  float            x   = inNum( t_n, IN_IN );
  uint32_t         now = tickMs( t_n );
  if ( !isnan( x ) ) {

    float alpha     = (float)kTickMs / ( paramNum( t_n, "time_ms" ) + (float)kTickMs );
    st->y           = st->valid ? st->y + alpha * ( x - st->y ) : x;
    st->valid       = true;
    st->lastValidMs = now;
  }
  else if ( st->valid && now - st->lastValidMs > kHoldMs ) {

    st->valid = false;
  }
  outNum( t_n, OUT_OUT, st->valid ? st->y : NAN );
}

const node_type_t g_node_smooth = {
  .type       = "smooth",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( smooth_state_t ),
  .tick       = smoothTick,
};
