// math_rate.c – Rate of change (proposal §4.2, Expert): how fast a number changes, per second, smoothed over a time
// constant, e.g. to notice a blocked nozzle when the speed falls quickly. An invalid input gives an invalid result
// and starts again.
#include <math.h>

#include "nodes/nodes.h"

enum { IN_VALUE };
enum { OUT_RATE };

typedef struct {
  bool  known;
  float last;
  float rate;
} rate_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Rate of change",
  "category": "math",
  "expert": true,
  "summary": "How fast a value changes, per second, e.g. to notice that the speed falls quickly.",
  "search": [ "rate", "change", "änderung", "derivative", "ableitung", "slope", "steigung", "speed of change", "per second", "trend" ],
  "inputs": [ { "id": "value", "name": "Value", "type": "num" } ],
  "outputs": [ { "id": "rate", "name": "Per second", "type": "num", "decimals": 2 } ],
  "params": [ { "id": "smooth", "name": "Smoothing", "type": "num", "default": 0.2, "min": 0, "unit": "s", "info": "Time constant: larger values calm a noisy input but react later." } ]
} );

static void rateTick( node_ctx_t * t_n ) {

  rate_state_t * st = t_n->state;
  float          v  = inNum( t_n, IN_VALUE );
  if ( isnan( v ) ) {

    st->known = false;
    outInvalid( t_n, OUT_RATE );
    return;
  }
  const float dt  = kTickMs / 1000.0f;
  float       raw = st->known ? ( v - st->last ) / dt : 0;
  float       tau = fmaxf( paramNum( t_n, "smooth" ), 0 );
  st->rate        = st->known ? st->rate + ( raw - st->rate ) * ( dt / ( tau + dt ) ) : 0;
  st->last        = v;
  st->known       = true;
  outNum( t_n, OUT_RATE, st->rate );
}

const node_type_t g_node_rate = {
  .type       = "rate",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( rate_state_t ),
  .tick       = rateTick,
};
