// logic_compare.c – Compare: a against b, with optional hysteresis (PLAN §4.5 Logic).
// With hysteresis h the result changes only when a crosses b ± h/2; "=" and "≠" use a tolerance of max(h, 1e-6).
#include <math.h>

#include "nodes/nodes.h"

enum { IN_A, IN_B };
enum { OUT_OUT };
typedef enum { OP_LT, OP_LE, OP_GT, OP_GE, OP_EQ, OP_NE } compare_op_t;

static const char * const kOps[] = { "<", "<=", ">", ">=", "=", "!=", NULL };

typedef struct {
  uint8_t op;     // compare_op_t
  bool    known;  // a result exists (hysteresis needs the previous one)
  bool    out;
} compare_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Compare",
  "category": "logic",
  "summary": "True when A compares to B as chosen, e.g. temperature below 35.",
  "search": [ "compare", "vergleich", "if", "wenn", "greater", "größer", "less", "kleiner", "equal", "gleich", "threshold", "schwelle" ],
  "info": "Hysteresis stops the result from flickering when A hovers around B: it only changes once A has crossed B by half the hysteresis.",
  "inputs": [
    { "id": "a", "name": "A", "type": "num" },
    { "id": "b", "name": "B", "type": "num", "param": "b" }
  ],
  "outputs": [ { "id": "out", "name": "Result", "type": "bool" } ],
  "params": [
    { "id": "op", "name": "Comparison", "type": "enum", "default": ">",
      "options": [ { "v": "<", "label": "<" }, { "v": "<=", "label": "≤" }, { "v": ">", "label": ">" },
                   { "v": ">=", "label": "≥" }, { "v": "=", "label": "=" }, { "v": "!=", "label": "≠" } ] },
    { "id": "b", "name": "B", "type": "num", "default": 0, "setting": true },
    { "id": "hysteresis", "name": "Hysteresis", "type": "num", "default": 0, "min": 0, "expert": true }
  ]
} );

static err_t compareInit( node_ctx_t * t_n ) {

  compare_state_t * st = t_n->state;
  st->op               = (uint8_t)nodeEnumIndex( t_n, "op", kOps, OP_GT );
  return ERR_OK;
}

static err_t compareParam( node_ctx_t * t_n, const char * t_id ) {

  (void)t_id;
  return compareInit( t_n );
}

// Without a previous result or hysteresis this is the plain comparison; otherwise the band b ± h/2 applies.
static bool compareEval( const compare_state_t * t_st, float t_a, float t_b, float t_h ) {

  float half = t_h / 2;
  bool  band = t_st->known && t_h > 0;
  bool  last = t_st->out;
  switch ( t_st->op ) {

    case OP_EQ: return fabsf( t_a - t_b ) <= fmaxf( t_h, 1e-6f );
    case OP_NE: return fabsf( t_a - t_b ) > fmaxf( t_h, 1e-6f );
    case OP_LT: return band ? ( last ? t_a <= t_b + half : t_a < t_b - half ) : t_a < t_b;
    case OP_LE: return band ? ( last ? t_a <= t_b + half : t_a <= t_b - half ) : t_a <= t_b;
    case OP_GE: return band ? ( last ? t_a >= t_b - half : t_a >= t_b + half ) : t_a >= t_b;
    default:    return band ? ( last ? t_a >= t_b - half : t_a > t_b + half ) : t_a > t_b;
  }
}

static void compareTick( node_ctx_t * t_n ) {

  compare_state_t * st = t_n->state;
  float             a  = inNum( t_n, IN_A );
  float             b  = inNum( t_n, IN_B );
  if ( isnan( a ) || isnan( b ) ) {

    outInvalid( t_n, OUT_OUT );
    return;
  }
  st->out   = compareEval( st, a, b, paramNum( t_n, "hysteresis" ) );
  st->known = true;
  outBool( t_n, OUT_OUT, st->out );
}

const node_type_t g_node_compare = {
  .type       = "compare",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( compare_state_t ),
  .init       = compareInit,
  .tick       = compareTick,
  .param      = compareParam,
};
