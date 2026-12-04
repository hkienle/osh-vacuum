// logic_edge.c – Edge: one-tick pulses when a bool rises, falls or changes (PLAN §4.5 Logic).
// An invalid input counts as off; the signal is taken as off before the first tick.
#include "nodes/nodes.h"

enum { IN_IN };
enum { OUT_RISE, OUT_FALL, OUT_CHANGE };

typedef struct {
  bool last;
} edge_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Edge",
  "category": "logic",
  "summary": "Gives a short pulse when a signal turns on, turns off, or either.",
  "search": [ "edge", "flanke", "rising", "falling", "steigend", "fallend", "change", "pulse", "trigger" ],
  "inputs": [ { "id": "in", "name": "In", "type": "bool" } ],
  "outputs": [
    { "id": "rise", "name": "Turned on", "type": "bool", "pulse": true },
    { "id": "fall", "name": "Turned off", "type": "bool", "pulse": true },
    { "id": "change", "name": "Changed", "type": "bool", "pulse": true }
  ]
} );

static void edgeTick( node_ctx_t * t_n ) {

  edge_state_t * st  = t_n->state;
  bool           now = inBool( t_n, IN_IN );
  outBool( t_n, OUT_RISE, now && !st->last );
  outBool( t_n, OUT_FALL, !now && st->last );
  outBool( t_n, OUT_CHANGE, now != st->last );
  st->last = now;
}

const node_type_t g_node_edge = {
  .type       = "edge",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( edge_state_t ),
  .tick       = edgeTick,
};
