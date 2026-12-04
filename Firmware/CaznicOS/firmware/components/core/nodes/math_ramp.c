// math_ramp.c – Ramp: limits how fast a number may rise and fall, per second (PLAN §4.5 Math). 0 means no limit.
// The first valid sample is taken as is; while the input is invalid the output is invalid and the ramp keeps its
// position.
#include <math.h>

#include "nodes/nodes.h"

enum { IN_IN };
enum { OUT_OUT };

typedef struct {
  float y;
  bool  started;
} ramp_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Ramp",
  "category": "math",
  "summary": "Lets a number change only gradually, e.g. a soft start.",
  "search": [ "ramp", "rampe", "soft start", "sanftanlauf", "slew", "gradual", "fade" ],
  "inputs": [ { "id": "in", "name": "In", "type": "num" } ],
  "outputs": [ { "id": "out", "name": "Out", "type": "num" } ],
  "params": [
    { "id": "up_per_s", "name": "Rise per second", "type": "num", "default": 100, "min": 0, "info": "0 = no limit" },
    { "id": "down_per_s", "name": "Fall per second", "type": "num", "default": 100, "min": 0, "info": "0 = no limit" }
  ]
} );

static float rampStep( float t_perS ) { return t_perS > 0 ? t_perS * (float)kTickMs / 1000.0f : INFINITY; }

static void rampTick( node_ctx_t * t_n ) {

  ramp_state_t * st = t_n->state;
  float          x  = inNum( t_n, IN_IN );
  if ( isnan( x ) ) {

    outInvalid( t_n, OUT_OUT );
    return;
  }
  float delta = st->started ? x - st->y : 0;
  st->y       = st->started ? st->y + nodeClamp( delta, -rampStep( paramNum( t_n, "down_per_s" ) ),
                                                   rampStep( paramNum( t_n, "up_per_s" ) ) )
                            : x;
  st->started = true;
  outNum( t_n, OUT_OUT, st->y );
}

const node_type_t g_node_ramp = {
  .type       = "ramp",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( ramp_state_t ),
  .tick       = rampTick,
};
