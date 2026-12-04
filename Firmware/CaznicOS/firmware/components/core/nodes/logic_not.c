// logic_not.c – Not: inverts a bool (PLAN §4.5 Logic). Invalid stays invalid.
#include "nodes/nodes.h"

enum { IN_IN };
enum { OUT_OUT };

static const char kDescriptor[] = CZ_JSON( {
  "name": "Not",
  "category": "logic",
  "summary": "Turns on into off and off into on.",
  "search": [ "not", "nicht", "invert", "umkehren", "negate", "opposite" ],
  "inputs": [ { "id": "in", "name": "In", "type": "bool" } ],
  "outputs": [ { "id": "out", "name": "Out", "type": "bool" } ]
} );

static void notTick( node_ctx_t * t_n ) {

  if ( !inValid( t_n, IN_IN ) ) {

    outInvalid( t_n, OUT_OUT );
    return;
  }
  outBool( t_n, OUT_OUT, !inBool( t_n, IN_IN ) );
}

const node_type_t g_node_not = {
  .type       = "not",
  .rev        = 1,
  .descriptor = kDescriptor,
  .tick       = notTick,
};
