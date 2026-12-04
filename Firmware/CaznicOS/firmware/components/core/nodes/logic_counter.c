// logic_counter.c – Counter: steps a value up or down on rising edges, clamped or wrapping (PLAN §4.5 Logic).
// `reset` (level) returns to the start value. Changing min / max live moves the value into the new range.
#include "nodes/nodes.h"

enum { IN_UP, IN_DOWN, IN_RESET };
enum { OUT_VALUE };

typedef struct {
  float value;
  bool  lastUp;
  bool  lastDown;
} counter_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Counter",
  "category": "logic",
  "summary": "Counts up and down in steps on each press.",
  "search": [ "counter", "zähler", "count", "zählen", "up down", "plus minus" ],
  "inputs": [
    { "id": "up", "name": "Up", "type": "bool" },
    { "id": "down", "name": "Down", "type": "bool" },
    { "id": "reset", "name": "Reset", "type": "bool" }
  ],
  "outputs": [ { "id": "value", "name": "Value", "type": "num", "widget": "bar" } ],
  "params": [
    { "id": "min", "name": "Minimum", "type": "num", "default": 0 },
    { "id": "max", "name": "Maximum", "type": "num", "default": 100 },
    { "id": "step", "name": "Step", "type": "num", "default": 10, "min": 0, "setting": true },
    { "id": "start", "name": "Start value", "type": "num", "default": 0 },
    { "id": "wrap", "name": "Wrap around", "type": "bool", "default": false,
      "info": "Past the maximum continue at the minimum and the other way round, instead of stopping." }
  ]
} );

// Brings a value back into [min, max]: clamped, or wrapped to the opposite end.
static float counterBound( const node_ctx_t * t_n, float t_v ) {

  float lo = paramNum( t_n, "min" ), hi = paramNum( t_n, "max" );
  if ( paramBool( t_n, "wrap" ) && ( t_v > hi || t_v < lo ) ) {

    return t_v > hi ? lo : hi;
  }
  return nodeClamp( t_v, lo, hi );
}

static err_t counterInit( node_ctx_t * t_n ) {

  counter_state_t * st = t_n->state;
  st->value            = nodeClamp( paramNum( t_n, "start" ), paramNum( t_n, "min" ), paramNum( t_n, "max" ) );
  return ERR_OK;
}

static err_t counterParam( node_ctx_t * t_n, const char * t_id ) {

  (void)t_id;
  counter_state_t * st = t_n->state;
  st->value            = nodeClamp( st->value, paramNum( t_n, "min" ), paramNum( t_n, "max" ) );
  return ERR_OK;
}

static void counterTick( node_ctx_t * t_n ) {

  counter_state_t * st   = t_n->state;
  float             step = paramNum( t_n, "step" );
  bool              up   = nodeRising( &st->lastUp, inBool( t_n, IN_UP ) );
  bool              down = nodeRising( &st->lastDown, inBool( t_n, IN_DOWN ) );
  if ( inBool( t_n, IN_RESET ) ) {

    counterInit( t_n );
  }
  else if ( up != down ) {

    st->value = counterBound( t_n, st->value + ( up ? step : -step ) );
  }
  outNum( t_n, OUT_VALUE, st->value );
}

const node_type_t g_node_counter = {
  .type       = "counter",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( counter_state_t ),
  .init       = counterInit,
  .tick       = counterTick,
  .param      = counterParam,
};
