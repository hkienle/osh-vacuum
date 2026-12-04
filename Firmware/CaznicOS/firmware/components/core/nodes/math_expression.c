// math_expression.c – Expression: a formula over inputs a–d in the driver expression language (PLAN §4.5, §5.5).
// Compiled when the node starts or the formula changes; an invalid input or a non-finite result gives an invalid
// output. Unconnected inputs are 0.
#include "base/expr.h"
#include "graph/params.h"
#include "nodes/nodes.h"

enum { IN_A, IN_B, IN_C, IN_D, IN_COUNT };
enum { OUT_OUT };

typedef struct {
  uint8_t  code[kExprMaxCode];
  uint16_t len;
} expression_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Expression",
  "category": "math",
  "summary": "Computes a formula from up to four numbers, e.g. a * 2 + b.",
  "search": [ "expression", "formula", "formel", "calc", "rechnen", "code", "script", "custom" ],
  "info": "Inputs are a, b, c and d. Operators + - * / % and comparisons, functions such as min, max, clamp, abs, round, sqrt, pow, sin, cos; cond ? x : y.",
  "expert": true,
  "inputs": [
    { "id": "a", "name": "a", "type": "num" }, { "id": "b", "name": "b", "type": "num" },
    { "id": "c", "name": "c", "type": "num" }, { "id": "d", "name": "d", "type": "num" }
  ],
  "outputs": [ { "id": "out", "name": "Result", "type": "num" } ],
  "params": [ { "id": "expr", "name": "Formula", "type": "expr", "default": "a", "max_len": 160 } ]
} );

static err_t expressionInit( node_ctx_t * t_n ) {

  expression_state_t * st   = t_n->state;
  size_t               used = 0;
  expr_error_t         err;
  st->len                   = 0;
  if ( ERR_OK != paramCheckExpr( t_n->desc, paramStr( t_n, "expr" ), st->code, sizeof st->code, &used, &err ) ) {

    return ERR_BAD_ARGS;  // validation rejects such formulas; this guards a corrupted document
  }
  st->len = (uint16_t)used;
  return ERR_OK;
}

static err_t expressionParam( node_ctx_t * t_n, const char * t_id ) {

  (void)t_id;
  return expressionInit( t_n );
}

static void expressionTick( node_ctx_t * t_n ) {

  const expression_state_t * st = t_n->state;
  double                     nums[IN_COUNT];
  double                     out = 0;
  for ( uint8_t k = 0; k < IN_COUNT; ++k ) {

    nums[k] = inNum( t_n, k );
  }
  expr_env_t env = { nums, NULL, NULL };
  if ( 0 == st->len || ERR_OK != exprEval( st->code, st->len, &env, &out ) ) {

    outInvalid( t_n, OUT_OUT );
    return;
  }
  outNum( t_n, OUT_OUT, (float)out );
}

const node_type_t g_node_expression = {
  .type       = "expression",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( expression_state_t ),
  .init       = expressionInit,
  .tick       = expressionTick,
  .param      = expressionParam,
};
