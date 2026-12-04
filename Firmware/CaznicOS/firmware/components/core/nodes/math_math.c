// math_math.c – Math: one arithmetic operation on a and b (PLAN §4.5 Math). Division or modulo by zero and other
// non-finite results are invalid. Modulo is floored: the result has the sign of b.
#include <math.h>

#include "nodes/nodes.h"

enum { IN_A, IN_B };
enum { OUT_OUT };
typedef enum { OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_MIN, OP_MAX, OP_AVG, OP_POW, OP_MOD, OP_ABS } math_op_t;

static const char * const kOps[] = { "add", "subtract", "multiply", "divide", "min",
                                     "max", "average",  "power",    "modulo", "abs", NULL };

typedef struct {
  uint8_t op;  // math_op_t
} math_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Math",
  "category": "math",
  "summary": "Adds, subtracts, multiplies, divides or compares two numbers.",
  "search": [ "math", "add", "plus", "subtract", "minus", "multiply", "mal", "divide", "geteilt", "rechnen", "calculate" ],
  "inputs": [
    { "id": "a", "name": "A", "type": "num" },
    { "id": "b", "name": "B", "type": "num", "param": "b" }
  ],
  "outputs": [ { "id": "out", "name": "Result", "type": "num" } ],
  "params": [
    { "id": "op", "name": "Operation", "type": "enum", "default": "add",
      "options": [ { "v": "add", "label": "A + B" }, { "v": "subtract", "label": "A − B" },
                   { "v": "multiply", "label": "A × B" }, { "v": "divide", "label": "A ÷ B" },
                   { "v": "min", "label": "Smaller of A and B" }, { "v": "max", "label": "Larger of A and B" },
                   { "v": "average", "label": "Average" }, { "v": "power", "label": "A to the power of B" },
                   { "v": "modulo", "label": "Remainder of A ÷ B" }, { "v": "abs", "label": "Absolute value of A" } ] },
    { "id": "b", "name": "B", "type": "num", "default": 0 }
  ]
} );

static err_t mathInit( node_ctx_t * t_n ) {

  math_state_t * st = t_n->state;
  st->op            = (uint8_t)nodeEnumIndex( t_n, "op", kOps, OP_ADD );
  return ERR_OK;
}

static err_t mathParam( node_ctx_t * t_n, const char * t_id ) {

  (void)t_id;
  return mathInit( t_n );
}

static float mathApply( uint8_t t_op, float t_a, float t_b ) {

  switch ( t_op ) {

    case OP_SUB: return t_a - t_b;
    case OP_MUL: return t_a * t_b;
    case OP_DIV: return 0 == t_b ? NAN : t_a / t_b;
    case OP_MIN: return fminf( t_a, t_b );
    case OP_MAX: return fmaxf( t_a, t_b );
    case OP_AVG: return ( t_a + t_b ) / 2;
    case OP_POW: return powf( t_a, t_b );
    case OP_MOD: return 0 == t_b ? NAN : t_a - t_b * floorf( t_a / t_b );
    case OP_ABS: return fabsf( t_a );
    default:     return t_a + t_b;
  }
}

static void mathTick( node_ctx_t * t_n ) {

  const math_state_t * st = t_n->state;
  float                a  = inNum( t_n, IN_A );
  float                b  = OP_ABS == st->op ? 0 : inNum( t_n, IN_B );  // abs ignores b
  outNum( t_n, OUT_OUT, isnan( a ) || isnan( b ) ? NAN : mathApply( st->op, a, b ) );
}

const node_type_t g_node_math = {
  .type       = "math",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( math_state_t ),
  .init       = mathInit,
  .tick       = mathTick,
  .param      = mathParam,
};
