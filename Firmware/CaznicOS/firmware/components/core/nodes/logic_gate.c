// logic_gate.c – Gate: passes a number while `open`, otherwise outputs the closed value (PLAN §4.5 Logic).
// An invalid `open` counts as closed.
#include "nodes/nodes.h"

enum { IN_IN, IN_OPEN };
enum { OUT_OUT };

static const char kDescriptor[] = CZ_JSON( {
  "name": "Gate",
  "category": "logic",
  "summary": "Lets a number through while Open is on; otherwise outputs the closed value.",
  "search": [ "gate", "enable", "freigabe", "block", "sperren", "allow", "only when", "nur wenn" ],
  "inputs": [
    { "id": "in", "name": "In", "type": "num" },
    { "id": "open", "name": "Open", "type": "bool", "default": true }
  ],
  "outputs": [ { "id": "out", "name": "Out", "type": "num" } ],
  "params": [ { "id": "closed_value", "name": "Value when closed", "type": "num", "default": 0 } ]
} );

static void gateTick( node_ctx_t * t_n ) {

  if ( !inBool( t_n, IN_OPEN ) ) {

    outNum( t_n, OUT_OUT, paramNum( t_n, "closed_value" ) );
    return;
  }
  outNum( t_n, OUT_OUT, inNum( t_n, IN_IN ) );  // NaN (invalid) passes as invalid
}

const node_type_t g_node_gate = {
  .type       = "gate",
  .rev        = 1,
  .descriptor = kDescriptor,
  .tick       = gateTick,
};
