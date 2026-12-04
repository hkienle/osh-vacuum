// math_aggregate.c – Sum / Min / Max: the sum, smallest, largest or average of up to eight numbers (PLAN §4.5). The
// inputs form one collecting input. Only connected inputs with a valid value take part; without any the result is
// invalid.
#include <math.h>

#include "nodes/nodes.h"

enum { IN_COUNT = 8 };
enum { OUT_OUT, OUT_COUNT };
typedef enum { OP_SUM, OP_MIN, OP_MAX, OP_AVG } aggregate_op_t;

static const char * const kOps[] = { "sum", "min", "max", "average", NULL };

typedef struct {
  uint8_t op;  // aggregate_op_t
} aggregate_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Sum / Min / Max",
  "category": "math",
  "summary": "The sum, smallest, largest or average of up to eight numbers.",
  "search": [ "sum", "summe", "add", "addieren", "total", "min", "max", "minimum", "maximum", "smallest", "kleinste",
              "largest", "größte", "average", "mittelwert", "durchschnitt" ],
  "info": "Wire up to eight numbers into Values. Only connected inputs with a valid value count; without any the result is invalid.",
  "inputs": [
    { "id": "v1", "name": "1", "type": "num", "group": "Values" }, { "id": "v2", "name": "2", "type": "num", "group": "Values" },
    { "id": "v3", "name": "3", "type": "num", "group": "Values" }, { "id": "v4", "name": "4", "type": "num", "group": "Values" },
    { "id": "v5", "name": "5", "type": "num", "group": "Values" }, { "id": "v6", "name": "6", "type": "num", "group": "Values" },
    { "id": "v7", "name": "7", "type": "num", "group": "Values" }, { "id": "v8", "name": "8", "type": "num", "group": "Values" }
  ],
  "outputs": [ { "id": "out", "name": "Result", "type": "num" } ],
  "params": [
    { "id": "op", "name": "Result", "type": "enum", "default": "sum",
      "options": [ { "v": "sum", "label": "Sum" }, { "v": "min", "label": "Smallest" }, { "v": "max", "label": "Largest" },
                   { "v": "average", "label": "Average" } ] }
  ]
} );

static err_t aggregateInit( node_ctx_t * t_n ) {

  aggregate_state_t * st = t_n->state;
  st->op                 = (uint8_t)nodeEnumIndex( t_n, "op", kOps, OP_SUM );
  return ERR_OK;
}

static err_t aggregateParam( node_ctx_t * t_n, const char * t_id ) {

  (void)t_id;
  return aggregateInit( t_n );
}

static void aggregateTick( node_ctx_t * t_n ) {

  const aggregate_state_t * st    = t_n->state;
  int                       count = 0;
  float                     sum = 0, lo = INFINITY, hi = -INFINITY;
  for ( uint8_t k = 0; k < IN_COUNT; ++k ) {

    if ( inConnected( t_n, k ) && nodeIn( t_n, k )->valid ) {

      float v = inNum( t_n, k );
      count++;
      sum += v;
      lo = fminf( lo, v );
      hi = fmaxf( hi, v );
    }
  }
  if ( 0 == count ) {

    outInvalid( t_n, OUT_OUT );
    return;
  }
  float out = OP_SUM == st->op ? sum : OP_MIN == st->op ? lo : OP_MAX == st->op ? hi : sum / (float)count;
  outNum( t_n, OUT_OUT, out );
}

const node_type_t g_node_aggregate = {
  .type       = "aggregate",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( aggregate_state_t ),
  .init       = aggregateInit,
  .tick       = aggregateTick,
  .param      = aggregateParam,
};
