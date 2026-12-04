// expr.h – Expression language of drivers and of the `expression` node (PLAN §5.5): compiler to RPN bytecode and
// evaluator. Pure and side-effect free; evaluation uses doubles, never allocates and never recurses.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/err.h"

enum {
  kExprMaxTokens = 96,   // tokens per expression
  kExprMaxStack  = 16,   // evaluation stack entries
  kExprMaxNest   = 16,   // compiler recursion: one level per parenthesis, unary operator and right-hand operand
                         // (about 150 bytes of stack each; formulas compile on the control task)
  kExprMaxLen    = 400,  // characters of one expression
  kExprMaxCode   = 512,  // bytecode bytes of one expression (worst case is below this)
};

// What an identifier refers to. Numbers live in a caller-owned double array (params, inputs, outputs, vars,
// locals); buffers are byte arrays that may only appear as the first argument of a decode function.
typedef enum { EXPR_SYM_NUM = 1, EXPR_SYM_BUF = 2 } expr_sym_kind_t;

typedef struct {
  uint8_t kind;   // expr_sym_kind_t
  uint8_t index;  // slot in expr_env_t.nums or .bufs
} expr_sym_t;

// Resolves an identifier (not terminated, t_len characters). Returns false if the name is unknown.
typedef bool ( *expr_resolve_t )( void * t_ctx, const char * t_name, size_t t_len, expr_sym_t * t_sym );

typedef struct {
  uint16_t col;      // 1-based column of the offending token
  char     msg[80];
} expr_error_t;

// Evaluation environment: number slots and buffers addressed by the indices the resolver handed out.
typedef struct {
  const double *          nums;
  const uint8_t * const * bufs;
  const uint16_t *        bufLens;  // valid bytes per buffer (the last read's length)
} expr_env_t;

// Compiles t_len characters of source into t_code (capacity t_cap). On success *t_used is the bytecode length.
// Returns ERR_OK or ERR_BAD_ARGS with t_err filled.
err_t exprCompile( const char * t_src, size_t t_len, expr_resolve_t t_resolve, void * t_ctx, uint8_t * t_code,
                   size_t t_cap, size_t * t_used, expr_error_t * t_err );

// Evaluates bytecode. Non-finite results (division by zero, invalid math) become NaN. Returns ERR_RANGE if a decode
// function reads outside a buffer, else ERR_OK.
err_t exprEval( const uint8_t * t_code, size_t t_len, const expr_env_t * t_env, double * t_out );

// Truth value used by conditions, `!`, `&&`, `||` and `?:`: non-zero and not NaN.
bool exprTruthy( double t_v );

// Number of identifier loads (symbol references) in compiled code; used by drivers to find inputs that are read.
// t_visit is called for every number slot loaded.
void exprForEachLoad( const uint8_t * t_code, size_t t_len, void ( *t_visit )( void * t_ctx, uint8_t t_slot ), void * t_ctx );
