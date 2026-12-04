// logic_logic.c – Logic: all of / any of / an odd number of / not all of / none of up to eight bool inputs (PLAN §4.5
// Logic). The inputs form one collecting input. Only connected inputs take part; an invalid input counts as false; with
// nothing connected the result is invalid.
#include "nodes/nodes.h"

enum { IN_COUNT = 8 };
enum { OUT_OUT };
typedef enum { OP_AND, OP_OR, OP_XOR, OP_NAND, OP_NOR } logic_op_t;

static const char * const kOps[] = { "and", "or", "xor", "nand", "nor", NULL };

typedef struct {
  uint8_t op;  // logic_op_t
} logic_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Logic",
  "category": "logic",
  "summary": "On when all, any or none of up to eight on/off signals are on (and, or, xor, nand, nor).",
  "search": [ "and", "or", "und", "oder", "xor", "both", "beide", "either", "boolean", "all of", "any of", "alle",
              "irgendein", "none", "keiner" ],
  "info": "Wire up to eight signals into Inputs. Only connected inputs count. An input without a valid value counts as off.",
  "inputs": [
    { "id": "a", "name": "A", "type": "bool", "group": "Inputs" }, { "id": "b", "name": "B", "type": "bool", "group": "Inputs" },
    { "id": "c", "name": "C", "type": "bool", "group": "Inputs" }, { "id": "d", "name": "D", "type": "bool", "group": "Inputs" },
    { "id": "e", "name": "E", "type": "bool", "group": "Inputs" }, { "id": "f", "name": "F", "type": "bool", "group": "Inputs" },
    { "id": "g", "name": "G", "type": "bool", "group": "Inputs" }, { "id": "h", "name": "H", "type": "bool", "group": "Inputs" }
  ],
  "outputs": [ { "id": "out", "name": "Result", "type": "bool" } ],
  "params": [
    { "id": "op", "name": "On when", "type": "enum", "default": "and",
      "options": [ { "v": "and", "label": "All of them are on (AND)" }, { "v": "or", "label": "Any of them is on (OR)" },
                   { "v": "xor", "label": "An odd number is on (XOR)" }, { "v": "nand", "label": "Not all are on (NAND)" },
                   { "v": "nor", "label": "None is on (NOR)" } ] }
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
