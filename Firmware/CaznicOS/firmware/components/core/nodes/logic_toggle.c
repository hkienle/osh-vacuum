// logic_toggle.c – Toggle: flips on each rising edge of `trigger`; `set` / `reset` force the state, reset wins
// (PLAN §4.5 Logic). Invalid inputs count as off.
#include "nodes/nodes.h"

enum { IN_TRIGGER, IN_SET, IN_RESET };
enum { OUT_STATE };

typedef struct {
  bool on;
  bool lastTrigger;
} toggle_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Toggle",
  "category": "logic",
  "summary": "Switches on and off with each press, e.g. a button that starts and stops the motor.",
  "search": [ "toggle", "umschalten", "latch", "flip-flop", "flipflop", "on off", "an aus", "set reset", "state", "memory" ],
  "inputs": [
    { "id": "trigger", "name": "Trigger", "type": "bool" },
    { "id": "set", "name": "Set", "type": "bool" },
    { "id": "reset", "name": "Reset", "type": "bool" }
  ],
  "outputs": [ { "id": "state", "name": "State", "type": "bool", "widget": "toggle" } ],
  "params": [ { "id": "start", "name": "On at start", "type": "bool", "default": false } ]
} );

static err_t toggleInit( node_ctx_t * t_n ) {

  toggle_state_t * st = t_n->state;
  st->on              = paramBool( t_n, "start" );
  return ERR_OK;
}

static void toggleTick( node_ctx_t * t_n ) {

  toggle_state_t * st     = t_n->state;
  bool             rising = nodeRising( &st->lastTrigger, inBool( t_n, IN_TRIGGER ) );
  if ( inBool( t_n, IN_RESET ) ) {

    st->on = false;
  }
  else if ( inBool( t_n, IN_SET ) ) {

    st->on = true;
  }
  else if ( rising ) {

    st->on = !st->on;
  }
  outBool( t_n, OUT_STATE, st->on );
}

const node_type_t g_node_toggle = {
  .type       = "toggle",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( toggle_state_t ),
  .init       = toggleInit,
  .tick       = toggleTick,
};
