// logic_logic.c – Logic: and / or / xor / nand / nor over up to four bool inputs (PLAN §4.5 Logic).
// Only connected inputs take part; an invalid input counts as false; with nothing connected the result is invalid.
#include "nodes/nodes.h"

enum { IN_A, IN_B, IN_C, IN_D, IN_COUNT };
enum { OUT_OUT };
typedef enum { OP_AND, OP_OR, OP_XOR, OP_NAND, OP_NOR } logic_op_t;

static const char * const kOps[] = { "and", "or", "xor", "nand", "nor", NULL };

typedef struct {
  uint8_t op;  // logic_op_t
} logic_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Logic",
  "category": "logic",
  "summary": "Combines up to four on/off signals: and, or, xor, nand, nor.",
  "search": [ "and", "or", "und", "oder", "xor", "both", "beide", "either", "boolean" ],
  "info": "Only connected inputs count. An input without a valid value counts as off.",
  "inputs": [
    { "id": "a", "name": "A", "type": "bool" }, { "id": "b", "name": "B", "type": "bool" },
    { "id": "c", "name": "C", "type": "bool" }, { "id": "d", "name": "D", "type": "bool" }
  ],
  "outputs": [ { "id": "out", "name": "Result", "type": "bool" } ],
  "params": [
    { "id": "op", "name": "Operation", "type": "enum", "default": "and",
      "options": [ { "v": "and", "label": "AND" }, { "v": "or", "label": "OR" }, { "v": "xor", "label": "XOR" },
                   { "v": "nand", "label": "NAND" }, { "v": "nor", "label": "NOR" } ] }
  ]
} );

static err_t logicInit( node_ctx_t * t_n ) {

  logic_state_t * st = t_n->state;
  st->op             = (uint8_t)nodeEnumIndex( t_n, "op", kOps, OP_AND );
  return ERR_OK;
}

static err_t logicParam( node_ctx_t * t_n, const char * t_id ) {

  (void)t_id;
  return logicInit( t_n );
}

static void logicTick( node_ctx_t * t_n ) {

  const logic_state_t * st        = t_n->state;
  int                   connected = 0, on = 0;
  for ( uint8_t k = 0; k < IN_COUNT; ++k ) {

    if ( inConnected( t_n, k ) ) {

      connected++;
      on += inBool( t_n, k );
    }
  }
  if ( 0 == connected ) {

    outInvalid( t_n, OUT_OUT );
    return;
  }
  bool all = on == connected, any = on > 0;
  bool out = OP_AND == st->op ? all : OP_OR == st->op ? any : OP_XOR == st->op ? ( on & 1 ) : OP_NAND == st->op ? !all : !any;
  outBool( t_n, OUT_OUT, out );
}

const node_type_t g_node_logic = {
  .type       = "logic",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( logic_state_t ),
  .init       = logicInit,
  .tick       = logicTick,
  .param      = logicParam,
};
