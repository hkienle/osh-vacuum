// logic_previous.c – Previous value: last tick's input (a unit delay, PLAN §4.3). The only way to build feedback:
// the type has a `post` hook, so the compiler orders it as a source and latches its input after every node ran.
#include "nodes/nodes.h"

enum { IN_IN };
enum { OUT_OUT };

typedef struct {
  value_t last;
} previous_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Previous value",
  "category": "logic",
  "breaks_loops": true,
  "summary": "The input's value from one tick (10 ms) ago. Needed in every feedback loop.",
  "search": [ "previous", "vorher", "last", "letzte", "feedback", "loop", "schleife", "unit delay" ],
  "expert": true,
  "inputs": [ { "id": "in", "name": "In", "type": "num" } ],
  "outputs": [ { "id": "out", "name": "Out", "type": "num" } ],
  "params": [ { "id": "start", "name": "Start value", "type": "num", "default": 0 } ]
} );

static err_t previousInit( node_ctx_t * t_n ) {

  previous_state_t * st = t_n->state;
  st->last              = valueNum( paramNum( t_n, "start" ) );
  return ERR_OK;
}

static void previousTick( node_ctx_t * t_n ) {

  previous_state_t * st = t_n->state;
  outValue( t_n, OUT_OUT, &st->last );
}

static void previousPost( node_ctx_t * t_n ) {

  previous_state_t * st = t_n->state;
  st->last              = *nodeIn( t_n, IN_IN );
}

const node_type_t g_node_previous = {
  .type       = "previous",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( previous_state_t ),
  .init       = previousInit,
  .tick       = previousTick,
  .post       = previousPost,
};
