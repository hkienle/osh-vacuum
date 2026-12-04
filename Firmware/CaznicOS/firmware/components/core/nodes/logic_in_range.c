// logic_in_range.c – In range (proposal §4.2): on while min ≤ value ≤ max. With hysteresis h (Expert) it turns on
// only once the value is h/2 inside the range and off once it is h/2 outside, so it does not flicker at an edge.
// An invalid value, min or max gives an invalid result.
#include <math.h>

#include "nodes/nodes.h"

enum { IN_VALUE, IN_MIN, IN_MAX };
enum { OUT_IN };

typedef struct {
  bool known;  // a result exists (hysteresis needs the previous one)
  bool in;
} range_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "In range",
  "category": "logic",
  "summary": "On while a value is between a minimum and a maximum, e.g. a temperature between 10 and 45 °C.",
  "search": [ "range", "bereich", "between", "zwischen", "window", "limit", "min", "max", "if", "wenn" ],
  "inputs": [
    { "id": "value", "name": "Value", "type": "num" },
    { "id": "min", "name": "Minimum", "type": "num", "param": "min" },
    { "id": "max", "name": "Maximum", "type": "num", "param": "max" }
  ],
  "outputs": [ { "id": "in", "name": "In range", "type": "bool" } ],
  "params": [
    { "id": "min", "name": "Minimum", "type": "num", "default": 10 },
    { "id": "max", "name": "Maximum", "type": "num", "default": 45 },
    { "id": "hysteresis", "name": "Hysteresis", "type": "num", "default": 0, "min": 0, "expert": true, "info": "Turns on only once the value is half of this inside the range, and off once it is half of this outside." }
  ]
} );

static void rangeTick( node_ctx_t * t_n ) {

  range_state_t * st = t_n->state;
  float           v  = inNum( t_n, IN_VALUE );
  float           lo = inNum( t_n, IN_MIN );
  float           hi = inNum( t_n, IN_MAX );
  if ( isnan( v ) || isnan( lo ) || isnan( hi ) ) {

    st->known = false;
    outInvalid( t_n, OUT_IN );
    return;
  }
  if ( lo > hi ) {

    float t = lo;
    lo      = hi;
    hi      = t;
  }
  float half = st->known ? fmaxf( paramNum( t_n, "hysteresis" ), 0 ) / 2 : 0;
  st->in     = st->known && st->in ? v >= lo - half && v <= hi + half : v >= lo + half && v <= hi - half;
  st->known  = true;
  outBool( t_n, OUT_IN, st->in );
}

const node_type_t g_node_in_range = {
  .type       = "in_range",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( range_state_t ),
  .tick       = rangeTick,
};
