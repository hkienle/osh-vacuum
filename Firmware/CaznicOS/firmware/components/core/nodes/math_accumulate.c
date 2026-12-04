// math_accumulate.c – Accumulate: adds gain × every change of `in` to a bounded value (PLAN §4.5 Math). Turns an
// endless encoder position into a level without a dead zone at the ends. `reset` (level) returns to the start value;
// an invalid input is skipped (the next valid sample starts a new reference).
#include <math.h>

#include "nodes/nodes.h"

enum { IN_IN, IN_RESET };
enum { OUT_VALUE };

typedef struct {
  float value;
  float last;
  bool  haveLast;
} accumulate_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Accumulate",
  "category": "math",
  "summary": "Turns the steps of a rotary encoder into a level that stays within limits.",
  "search": [ "accumulate", "sum", "summe", "integrate", "integral", "total", "energy", "energie" ],
  "inputs": [
    { "id": "in", "name": "In", "type": "num" },
    { "id": "reset", "name": "Reset", "type": "bool" }
  ],
  "outputs": [ { "id": "value", "name": "Value", "type": "num", "widget": "bar" } ],
  "params": [
    { "id": "gain", "name": "Change per step", "type": "num", "default": 1 },
    { "id": "min", "name": "Minimum", "type": "num", "default": 0 },
    { "id": "max", "name": "Maximum", "type": "num", "default": 100 },
    { "id": "start", "name": "Start value", "type": "num", "default": 0, "setting": true }
  ]
} );

static float accumulateBound( const node_ctx_t * t_n, float t_v ) { return nodeClamp( t_v, paramNum( t_n, "min" ), paramNum( t_n, "max" ) ); }

static err_t accumulateInit( node_ctx_t * t_n ) {

  accumulate_state_t * st = t_n->state;
  st->value               = accumulateBound( t_n, paramNum( t_n, "start" ) );
  return ERR_OK;
}

static err_t accumulateParam( node_ctx_t * t_n, const char * t_id ) {

  (void)t_id;
  accumulate_state_t * st = t_n->state;
  st->value               = accumulateBound( t_n, st->value );
  return ERR_OK;
}

static void accumulateTick( node_ctx_t * t_n ) {

  accumulate_state_t * st = t_n->state;
  float                x  = inNum( t_n, IN_IN );
  if ( inBool( t_n, IN_RESET ) ) {

    accumulateInit( t_n );
  }
  else if ( !isnan( x ) && st->haveLast ) {

    st->value = accumulateBound( t_n, st->value + paramNum( t_n, "gain" ) * ( x - st->last ) );
  }
  st->haveLast = !isnan( x );
  st->last     = x;
  outNum( t_n, OUT_VALUE, st->value );
}

const node_type_t g_node_accumulate = {
  .type       = "accumulate",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( accumulate_state_t ),
  .init       = accumulateInit,
  .tick       = accumulateTick,
  .param      = accumulateParam,
};
