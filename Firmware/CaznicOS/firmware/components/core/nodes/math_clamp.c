// math_clamp.c – Clamp: limits a number to [min, max] (PLAN §4.5 Math); swapped bounds are put in order.
#include <math.h>

#include "nodes/nodes.h"

enum { IN_IN };
enum { OUT_OUT };

static const char kDescriptor[] = CZ_JSON( {
  "name": "Clamp",
  "category": "math",
  "summary": "Keeps a number between a minimum and a maximum.",
  "search": [ "clamp", "limit", "begrenzen", "min", "max", "range", "bereich" ],
  "inputs": [ { "id": "in", "name": "In", "type": "num" } ],
  "outputs": [ { "id": "out", "name": "Out", "type": "num" } ],
  "params": [
    { "id": "min", "name": "Minimum", "type": "num", "default": 0 },
    { "id": "max", "name": "Maximum", "type": "num", "default": 100, "setting": true }
  ]
} );

static void clampTick( node_ctx_t * t_n ) {

  float in = inNum( t_n, IN_IN );
  outNum( t_n, OUT_OUT, isnan( in ) ? NAN : nodeClamp( in, paramNum( t_n, "min" ), paramNum( t_n, "max" ) ) );
}

const node_type_t g_node_clamp = {
  .type       = "clamp",
  .rev        = 1,
  .descriptor = kDescriptor,
  .tick       = clampTick,
};
