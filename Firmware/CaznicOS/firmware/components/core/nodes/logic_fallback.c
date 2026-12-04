// logic_fallback.c – Fallback: the input when valid, otherwise a fixed value; `out` is always valid (PLAN §4.5).
#include "nodes/nodes.h"

enum { IN_IN };
enum { OUT_OUT, OUT_VALID };

static const char kDescriptor[] = CZ_JSON( {
  "name": "Fallback",
  "category": "logic",
  "summary": "Replaces a missing value, e.g. a sensor that sees nothing, with a fixed number.",
  "search": [ "fallback", "default", "ersatz", "invalid", "ungültig", "missing", "sensor lost" ],
  "inputs": [ { "id": "in", "name": "In", "type": "num" } ],
  "outputs": [
    { "id": "out", "name": "Out", "type": "num" },
    { "id": "valid", "name": "Input valid", "type": "bool" }
  ],
  "params": [ { "id": "value", "name": "Value when missing", "type": "num", "default": 0 } ]
} );

static void fallbackTick( node_ctx_t * t_n ) {

  bool valid = inValid( t_n, IN_IN );
  outNum( t_n, OUT_OUT, valid ? inNum( t_n, IN_IN ) : paramNum( t_n, "value" ) );
  outBool( t_n, OUT_VALID, valid );
}

const node_type_t g_node_fallback = {
  .type       = "fallback",
  .rev        = 1,
  .descriptor = kDescriptor,
  .tick       = fallbackTick,
};
