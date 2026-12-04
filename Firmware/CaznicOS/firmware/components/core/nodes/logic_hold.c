// logic_hold.c – Sample & hold: follows `in`, freezes the last value while `hold` is on (PLAN §4.5 Logic).
#include "nodes/nodes.h"

enum { IN_IN, IN_HOLD };
enum { OUT_OUT };

typedef struct {
  value_t held;
} hold_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Sample & hold",
  "category": "logic",
  "summary": "Follows a number and freezes it while Hold is on.",
  "search": [ "hold", "halten", "sample", "freeze", "einfrieren", "latch", "snapshot" ],
  "inputs": [
    { "id": "in", "name": "In", "type": "num" },
    { "id": "hold", "name": "Hold", "type": "bool" }
  ],
  "outputs": [ { "id": "out", "name": "Out", "type": "num" } ]
} );

static err_t holdInit( node_ctx_t * t_n ) {

  hold_state_t * st = t_n->state;
  st->held          = valueInvalid( VAL_NUM );
  return ERR_OK;
}

static void holdTick( node_ctx_t * t_n ) {

  hold_state_t * st = t_n->state;
  if ( !inBool( t_n, IN_HOLD ) ) {

    st->held = *nodeIn( t_n, IN_IN );
  }
  outValue( t_n, OUT_OUT, &st->held );
}

const node_type_t g_node_hold = {
  .type       = "hold",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( hold_state_t ),
  .init       = holdInit,
  .tick       = holdTick,
};
