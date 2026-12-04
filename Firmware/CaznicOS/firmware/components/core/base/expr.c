// expr.c – Expression language of drivers and of the `expression` node (PLAN §5.5): compiler to RPN bytecode and
// evaluator. The compiler is a Pratt parser over a streaming lexer; the evaluator is a flat loop over a fixed stack.
#include "base/expr.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ================================================================ bytecode

typedef enum {
  OPC_CONST = 1,  // + 8 bytes double
  OPC_LOAD,       // + slot
  OPC_CALL,       // + function id + buffer index (0 when the function takes no buffer)
  OPC_NEG,
  OPC_NOT,
  OPC_BNOT,
  OPC_MUL,
  OPC_DIV,
  OPC_MOD,
  OPC_ADD,
  OPC_SUB,
  OPC_SHL,
  OPC_SHR,
  OPC_LT,
  OPC_LE,
  OPC_GT,
  OPC_GE,
  OPC_EQ,
  OPC_NE,
  OPC_BAND,
  OPC_BXOR,
  OPC_BOR,
  OPC_LAND,  // && and || are tokens only: they compile to the jumps below
  OPC_LOR,
  OPC_BOOL,  // top → 1 if truthy, else 0
  // jumps: + forward distance (16 bits, little endian) counted from the end of the instruction
  OPC_JMP,   // always
  OPC_JF,    // pops the condition, jumps if it is false (?:)
  OPC_ANDJ,  // &&: if the top is false it becomes 0 and the jump is taken, else it is popped
  OPC_ORJ,   // ||: if the top is true it becomes 1 and the jump is taken, else it is popped
} opcode_t;

// ================================================================ functions

typedef enum {
  FN_U8, FN_S8, FN_U16BE, FN_U16LE, FN_S16BE, FN_S16LE, FN_U24BE, FN_U24LE, FN_S24BE, FN_S24LE,
  FN_U32BE, FN_U32LE, FN_S32BE, FN_S32LE,  // decode functions: (buf, offset)
  FN_LEN, FN_CRC8, FN_CRC16, FN_CRC16R, FN_BITS, FN_SX, FN_MIN, FN_MAX, FN_CLAMP, FN_ABS, FN_FLOOR, FN_CEIL, FN_ROUND, FN_SQRT,
  FN_POW, FN_EXP, FN_LN, FN_LOG10, FN_SIN, FN_COS, FN_ATAN2, FN_DEG, FN_RAD, FN_ISNAN, FN_R, FN_G, FN_B, FN_RGB,
  FN_COUNT
} fn_id_t;

typedef struct {
  const char * name;
  uint8_t      argc;    // including the buffer argument
  bool         buf;     // first argument is a buffer
} fn_def_t;

static const fn_def_t kFns[FN_COUNT] = {
  [FN_U8] = { "u8", 2, true },        [FN_S8] = { "s8", 2, true },
  [FN_U16BE] = { "u16be", 2, true },  [FN_U16LE] = { "u16le", 2, true },
  [FN_S16BE] = { "s16be", 2, true },  [FN_S16LE] = { "s16le", 2, true },
  [FN_U24BE] = { "u24be", 2, true },  [FN_U24LE] = { "u24le", 2, true },
  [FN_S24BE] = { "s24be", 2, true },  [FN_S24LE] = { "s24le", 2, true },
  [FN_U32BE] = { "u32be", 2, true },  [FN_U32LE] = { "u32le", 2, true },
  [FN_S32BE] = { "s32be", 2, true },  [FN_S32LE] = { "s32le", 2, true },
  [FN_LEN] = { "len", 1, true },      [FN_CRC8] = { "crc8", 5, true },
  [FN_CRC16] = { "crc16", 5, true },  [FN_CRC16R] = { "crc16r", 5, true },
  [FN_BITS] = { "bits", 3, false },   [FN_SX] = { "sx", 2, false },
  [FN_MIN] = { "min", 2, false },     [FN_MAX] = { "max", 2, false },
  [FN_CLAMP] = { "clamp", 3, false }, [FN_ABS] = { "abs", 1, false },
  [FN_FLOOR] = { "floor", 1, false }, [FN_CEIL] = { "ceil", 1, false },
  [FN_ROUND] = { "round", 1, false }, [FN_SQRT] = { "sqrt", 1, false },
  [FN_POW] = { "pow", 2, false },     [FN_EXP] = { "exp", 1, false },
  [FN_LN] = { "ln", 1, false },       [FN_LOG10] = { "log10", 1, false },
  [FN_SIN] = { "sin", 1, false },     [FN_COS] = { "cos", 1, false },
  [FN_ATAN2] = { "atan2", 2, false }, [FN_DEG] = { "deg", 1, false },
  [FN_RAD] = { "rad", 1, false },     [FN_ISNAN] = { "isnan", 1, false },
  [FN_R] = { "r", 1, false },         [FN_G] = { "g", 1, false },
  [FN_B] = { "b", 1, false },         [FN_RGB] = { "rgb", 3, false },
};

// Width in bytes, signedness and byte order of the decode functions FN_U8..FN_S32LE.
static const struct {
  uint8_t width;
  bool    sign;
  bool    be;
} kDecode[] = {
  { 1, false, true }, { 1, true, true },  { 2, false, true }, { 2, false, false }, { 2, true, true },
  { 2, true, false }, { 3, false, true }, { 3, false, false }, { 3, true, true },  { 3, true, false },
  { 4, false, true }, { 4, false, false }, { 4, true, true }, { 4, true, false },
};

// ================================================================ lexer

typedef enum { TK_END, TK_NUM, TK_IDENT, TK_OP, TK_LPAREN, TK_RPAREN, TK_COMMA, TK_QUESTION, TK_COLON, TK_BAD } tok_kind_t;

typedef struct {
  uint8_t      kind;
  uint8_t      op;    // opcode for TK_OP
  uint16_t     col;
  const char * s;
  size_t       len;
  double       num;
} token_t;

typedef struct {
  const char *   src;
  size_t         srcLen;
  size_t         pos;
  token_t        cur;
  uint16_t       prevCol;  // column of the token before `cur`, where code emission errors are reported
  int            tokens;
  uint8_t *      code;
  size_t         cap;
  size_t         len;
  int            depth;
  int            maxDepth;
  int            nest;
  expr_resolve_t resolve;
  void *         ctx;
  expr_error_t * err;
  bool           failed;
} parser_t;

static const struct {
  const char * text;
  uint8_t      op;
} kOps[] = {  // two-character operators first
  { "<<", OPC_SHL }, { ">>", OPC_SHR }, { "<=", OPC_LE }, { ">=", OPC_GE }, { "==", OPC_EQ }, { "!=", OPC_NE },
  { "&&", OPC_LAND }, { "||", OPC_LOR }, { "*", OPC_MUL }, { "/", OPC_DIV }, { "%", OPC_MOD }, { "+", OPC_ADD },
  { "-", OPC_SUB }, { "<", OPC_LT }, { ">", OPC_GT }, { "&", OPC_BAND }, { "^", OPC_BXOR }, { "|", OPC_BOR },
  { "!", OPC_NOT }, { "~", OPC_BNOT },
};

static void fail( parser_t * t_p, uint16_t t_col, const char * t_fmt, const char * t_arg, size_t t_argLen ) {

  if ( t_p->failed ) {

    return;
  }
  t_p->failed   = true;
  t_p->err->col = t_col;
  char arg[32];
  size_t n = t_argLen < sizeof arg - 1 ? t_argLen : sizeof arg - 1;
  memcpy( arg, t_arg ? t_arg : "", t_arg ? n : 0 );
  arg[t_arg ? n : 0] = 0;
  snprintf( t_p->err->msg, sizeof t_p->err->msg, t_fmt, arg );
}

static bool isIdentStart( char t_c ) { return ( t_c >= 'a' && t_c <= 'z' ) || ( t_c >= 'A' && t_c <= 'Z' ) || '_' == t_c; }

static bool isIdentChar( char t_c ) { return isIdentStart( t_c ) || ( t_c >= '0' && t_c <= '9' ); }

// True if s[n] continues a number literal: digits, letters (hex digits, exponent, suffix errors), '.', or the sign
// of a decimal exponent ("1e-3").
static bool numberContinues( const char * t_s, size_t t_n, bool t_hex ) {

  char c = t_s[t_n];
  if ( isIdentChar( c ) || '.' == c ) {

    return true;
  }
  return ( '+' == c || '-' == c ) && !t_hex && ( 'e' == t_s[t_n - 1] || 'E' == t_s[t_n - 1] );
}

static void lexNumber( parser_t * t_p, token_t * t_t ) {

  char         buf[40];
  const char * s     = t_p->src + t_p->pos;
  size_t       max   = t_p->srcLen - t_p->pos;
  bool         isHex = max > 2 && '0' == s[0] && ( 'x' == s[1] || 'X' == s[1] );
  size_t       n     = 0;
  while ( n < max && n < sizeof buf - 1 && ( 0 == n || numberContinues( s, n, isHex ) ) ) {

    buf[n] = s[n];
    n++;
  }
  buf[n]     = 0;
  char * end = NULL;
  t_t->num   = isHex ? (double)strtoull( buf + 2, &end, 16 ) : strtod( buf, &end );
  t_t->kind  = ( end && 0 == *end && end != buf + ( isHex ? 2 : 0 ) ) ? TK_NUM : TK_BAD;
  t_t->len   = n;
  t_p->pos += n;
}

static bool lexOperator( parser_t * t_p, token_t * t_t ) {

  const char * s   = t_p->src + t_p->pos;
  size_t       max = t_p->srcLen - t_p->pos;
  for ( size_t k = 0; k < sizeof kOps / sizeof kOps[0]; ++k ) {

    size_t n = strlen( kOps[k].text );
    if ( n <= max && 0 == strncmp( s, kOps[k].text, n ) ) {

      t_t->kind = TK_OP;
      t_t->op   = kOps[k].op;
      t_t->len  = n;
      t_p->pos += n;
      return true;
    }
  }
  return false;
}

static void lexSingle( parser_t * t_p, token_t * t_t, char t_c ) {

  switch ( t_c ) {

    case '(': t_t->kind = TK_LPAREN; break;
    case ')': t_t->kind = TK_RPAREN; break;
    case ',': t_t->kind = TK_COMMA; break;
    case '?': t_t->kind = TK_QUESTION; break;
    case ':': t_t->kind = TK_COLON; break;
    default:  t_t->kind = TK_BAD; break;
  }
  t_t->len = 1;
  t_p->pos++;
}

// Reads the next token into t_p->cur and counts it against the token limit.
static void next( parser_t * t_p ) {

  while ( t_p->pos < t_p->srcLen && ( ' ' == t_p->src[t_p->pos] || '\t' == t_p->src[t_p->pos] ) ) {

    t_p->pos++;
  }
  token_t * t  = &t_p->cur;
  t_p->prevCol = t->col;
  memset( t, 0, sizeof *t );
  t->col = (uint16_t)( t_p->pos + 1 );
  t->s   = t_p->src + t_p->pos;
  if ( t_p->pos >= t_p->srcLen ) {

    t->kind = TK_END;
    return;
  }
  if ( ++t_p->tokens > kExprMaxTokens ) {

    fail( t_p, t->col, "expression too long (more than 96 tokens)", NULL, 0 );
  }
  char c = t_p->src[t_p->pos];
  if ( ( c >= '0' && c <= '9' ) || ( '.' == c && t_p->pos + 1 < t_p->srcLen && t_p->src[t_p->pos + 1] >= '0' &&
                                     t_p->src[t_p->pos + 1] <= '9' ) ) {

    lexNumber( t_p, t );
  }
  else if ( isIdentStart( c ) ) {

    while ( t_p->pos < t_p->srcLen && isIdentChar( t_p->src[t_p->pos] ) ) {

      t_p->pos++;
    }
    t->kind = TK_IDENT;
    t->len  = (size_t)( t_p->src + t_p->pos - t->s );
  }
  else if ( !lexOperator( t_p, t ) ) {

    lexSingle( t_p, t, c );
  }
  if ( TK_BAD == t->kind ) {

    fail( t_p, t->col, "unexpected '%s'", t->s, t->len ? t->len : 1 );
  }
}

// ================================================================ emitter

static void emit( parser_t * t_p, const void * t_bytes, size_t t_n, int t_stackDelta ) {

  if ( t_p->failed ) {

    return;
  }
  if ( t_p->len + t_n > t_p->cap ) {

    fail( t_p, t_p->prevCol, "expression too complex", NULL, 0 );
    return;
  }
  memcpy( t_p->code + t_p->len, t_bytes, t_n );
  t_p->len += t_n;
  t_p->depth += t_stackDelta;
  if ( t_p->depth > t_p->maxDepth ) {

    t_p->maxDepth = t_p->depth;
  }
  if ( t_p->depth > kExprMaxStack ) {

    fail( t_p, t_p->prevCol, "expression needs more than 16 stack entries", NULL, 0 );
  }
}

static void emitOp( parser_t * t_p, uint8_t t_op, int t_stackDelta ) { emit( t_p, &t_op, 1, t_stackDelta ); }

static void emitConst( parser_t * t_p, double t_v ) {

  uint8_t b[9] = { OPC_CONST };
  memcpy( b + 1, &t_v, sizeof t_v );
  emit( t_p, b, sizeof b, 1 );
}

// ================================================================ parser

static void parseExpr( parser_t * t_p, int t_minBp );

static bool tokenIs( const token_t * t_t, const char * t_word ) {

  return TK_IDENT == t_t->kind && strlen( t_word ) == t_t->len && 0 == strncmp( t_t->s, t_word, t_t->len );
}

static int findFunction( const token_t * t_t ) {

  for ( int k = 0; k < FN_COUNT; ++k ) {

    if ( tokenIs( t_t, kFns[k].name ) ) {

      return k;
    }
  }
  return -1;
}

static void expect( parser_t * t_p, tok_kind_t t_kind, const char * t_what ) {

  if ( t_p->cur.kind != t_kind ) {

    fail( t_p, t_p->cur.col, "expected %s", t_what, strlen( t_what ) );
    return;
  }
  next( t_p );
}

// The buffer argument of a decode function: an identifier that resolves to a buffer.
static uint8_t parseBufferArg( parser_t * t_p ) {

  expr_sym_t sym = { 0 };
  token_t    t   = t_p->cur;
  if ( TK_IDENT != t.kind || !t_p->resolve || !t_p->resolve( t_p->ctx, t.s, t.len, &sym ) ) {

    fail( t_p, t.col, TK_IDENT == t.kind ? "unknown buffer '%s'" : "expected a buffer name", t.s, t.len );
    return 0;
  }
  if ( EXPR_SYM_BUF != sym.kind ) {

    fail( t_p, t.col, "'%s' is not a buffer", t.s, t.len );
    return 0;
  }
  next( t_p );
  return sym.index;
}

static void parseCall( parser_t * t_p, int t_fn, const token_t * t_name ) {

  const fn_def_t * f   = &kFns[t_fn];
  uint8_t          buf = 0;
  next( t_p );  // '('
  int args = 0;
  if ( f->buf ) {

    buf  = parseBufferArg( t_p );
    args = 1;
  }
  while ( !t_p->failed && TK_RPAREN != t_p->cur.kind && TK_END != t_p->cur.kind ) {

    if ( args > 0 ) {

      expect( t_p, TK_COMMA, "','" );
    }
    parseExpr( t_p, 0 );
    args++;
  }
  expect( t_p, TK_RPAREN, "')'" );
  if ( !t_p->failed && args != f->argc ) {

    char msg[48];
    snprintf( msg, sizeof msg, "%s expects %d argument%s", f->name, f->argc, 1 == f->argc ? "" : "s" );
    fail( t_p, t_name->col, "%s", msg, strlen( msg ) );
    return;
  }
  uint8_t b[3] = { OPC_CALL, (uint8_t)t_fn, buf };
  emit( t_p, b, sizeof b, 1 - ( f->argc - ( f->buf ? 1 : 0 ) ) );
}

static void parseIdentifier( parser_t * t_p ) {

  token_t t = t_p->cur;
  next( t_p );
  if ( TK_LPAREN == t_p->cur.kind ) {

    int fn = findFunction( &t );
    if ( fn < 0 ) {

      fail( t_p, t.col, "unknown function '%s'", t.s, t.len );
      return;
    }
    parseCall( t_p, fn, &t );
    return;
  }
  if ( tokenIs( &t, "true" ) || tokenIs( &t, "false" ) || tokenIs( &t, "nan" ) ) {

    emitConst( t_p, tokenIs( &t, "true" ) ? 1.0 : tokenIs( &t, "false" ) ? 0.0 : NAN );
    return;
  }
  expr_sym_t sym = { 0 };
  if ( !t_p->resolve || !t_p->resolve( t_p->ctx, t.s, t.len, &sym ) ) {

    fail( t_p, t.col, "unknown name '%s'", t.s, t.len );
    return;
  }
  if ( EXPR_SYM_BUF == sym.kind ) {

    fail( t_p, t.col, "buffer '%s' can only be the first argument of a decode function", t.s, t.len );
    return;
  }
  uint8_t b[2] = { OPC_LOAD, sym.index };
  emit( t_p, b, sizeof b, 1 );
}

static void parsePrimary( parser_t * t_p ) {

  if ( t_p->failed ) {

    return;  // stop at the first error: no recursion over the rest of the input
  }
  token_t t = t_p->cur;
  switch ( t.kind ) {

    case TK_NUM:
      next( t_p );
      emitConst( t_p, t.num );
      return;
    case TK_IDENT: parseIdentifier( t_p ); return;
    case TK_LPAREN:
      next( t_p );
      parseExpr( t_p, 0 );
      expect( t_p, TK_RPAREN, "')'" );
      return;
    case TK_OP:
      if ( OPC_SUB == t.op || OPC_NOT == t.op || OPC_BNOT == t.op || OPC_ADD == t.op ) {

        next( t_p );
        parseExpr( t_p, 12 );
        if ( OPC_ADD != t.op ) {

          emitOp( t_p, OPC_SUB == t.op ? OPC_NEG : t.op, 0 );
        }
        return;
      }
      break;
    case TK_END: fail( t_p, t.col, "unexpected end of expression", NULL, 0 ); return;
    default:     break;
  }
  fail( t_p, t.col, "unexpected '%s'", t.s, t.len ? t.len : 1 );
}

// Left binding power of a binary operator token, 0 if the token does not continue an expression.
static int bindingPower( const token_t * t_t ) {

  if ( TK_QUESTION == t_t->kind ) return 1;
  if ( TK_OP != t_t->kind ) return 0;
  switch ( t_t->op ) {

    case OPC_LOR:  return 2;
    case OPC_LAND: return 3;
    case OPC_BOR:  return 4;
    case OPC_BXOR: return 5;
    case OPC_BAND: return 6;
    case OPC_EQ:
    case OPC_NE:   return 7;
    case OPC_LT:
    case OPC_LE:
    case OPC_GT:
    case OPC_GE:   return 8;
    case OPC_SHL:
    case OPC_SHR:  return 9;
    case OPC_ADD:
    case OPC_SUB:  return 10;
    case OPC_MUL:
    case OPC_DIV:
    case OPC_MOD:  return 11;
    default:       return 0;
  }
}

// Emits a jump with a placeholder distance; returns the position of the distance (for patchJump).
static size_t emitJump( parser_t * t_p, uint8_t t_op, int t_stackDelta ) {

  uint8_t b[3] = { t_op, 0, 0 };
  emit( t_p, b, sizeof b, t_stackDelta );
  return t_p->len - 2;
}

// Points the jump whose distance sits at t_at to the next instruction.
static void patchJump( parser_t * t_p, size_t t_at ) {

  if ( !t_p->failed ) {

    size_t d            = t_p->len - ( t_at + 2 );
    t_p->code[t_at]     = (uint8_t)( d & 0xFF );
    t_p->code[t_at + 1] = (uint8_t)( d >> 8 );
  }
}

// Only the chosen branch runs, so a guarded decode (len(d) > 2 ? u8(d, 2) : 0) never reads out of range.
static void parseTernary( parser_t * t_p ) {

  next( t_p );  // '?'
  size_t toElse = emitJump( t_p, OPC_JF, -1 );
  parseExpr( t_p, 0 );
  expect( t_p, TK_COLON, "':'" );
  size_t toEnd = emitJump( t_p, OPC_JMP, -1 );  // the else branch starts without the then value
  patchJump( t_p, toElse );
  parseExpr( t_p, 0 );  // right-associative: a ? b : c ? d : e = a ? b : (c ? d : e)
  patchJump( t_p, toEnd );
}

// a && b, a || b: b runs only when a does not decide the result.
static void parseLogic( parser_t * t_p, uint8_t t_op, int t_bp ) {

  next( t_p );
  size_t toEnd = emitJump( t_p, OPC_LAND == t_op ? OPC_ANDJ : OPC_ORJ, -1 );
  parseExpr( t_p, t_bp );
  emitOp( t_p, OPC_BOOL, 0 );
  patchJump( t_p, toEnd );
}

static void parseExpr( parser_t * t_p, int t_minBp ) {

  if ( t_p->failed ) {

    return;
  }
  if ( t_p->nest >= kExprMaxNest ) {

    fail( t_p, t_p->cur.col, "expression nested too deeply", NULL, 0 );
    return;
  }
  t_p->nest++;
  parsePrimary( t_p );
  while ( !t_p->failed ) {

    int bp = bindingPower( &t_p->cur );
    if ( bp <= t_minBp ) {

      break;
    }
    if ( TK_QUESTION == t_p->cur.kind ) {

      parseTernary( t_p );
      continue;
    }
    uint8_t op = t_p->cur.op;
    if ( OPC_LAND == op || OPC_LOR == op ) {

      parseLogic( t_p, op, bp );
      continue;
    }
    next( t_p );
    parseExpr( t_p, bp );
    emitOp( t_p, op, -1 );
  }
  t_p->nest--;
}

err_t exprCompile( const char * t_src, size_t t_len, expr_resolve_t t_resolve, void * t_ctx, uint8_t * t_code,
                   size_t t_cap, size_t * t_used, expr_error_t * t_err ) {

  parser_t p = { .src = t_src, .srcLen = t_len, .code = t_code, .cap = t_cap, .resolve = t_resolve, .ctx = t_ctx, .err = t_err };
  memset( t_err, 0, sizeof *t_err );
  if ( t_len > kExprMaxLen ) {

    _Static_assert( 400 == kExprMaxLen, "the message names the limit" );
    fail( &p, 1, "expression too long (more than 400 characters)", NULL, 0 );
    return ERR_BAD_ARGS;
  }
  next( &p );
  if ( TK_END == p.cur.kind ) {

    fail( &p, 1, "empty expression", NULL, 0 );
  }
  parseExpr( &p, 0 );
  if ( !p.failed && TK_END != p.cur.kind ) {

    fail( &p, p.cur.col, "unexpected '%s'", p.cur.s, p.cur.len ? p.cur.len : 1 );
  }
  if ( p.failed ) {

    return ERR_BAD_ARGS;
  }
  *t_used = p.len;
  return ERR_OK;
}

// ================================================================ evaluator

static const double kPi = 3.14159265358979323846;

bool exprTruthy( double t_v ) { return !isnan( t_v ) && 0.0 != t_v; }

static uint32_t toU32( double t_v ) {

  if ( !isfinite( t_v ) ) {

    return 0;
  }
  return (uint32_t)(int64_t)fmod( trunc( t_v ), 4294967296.0 );
}

static double sanitize( double t_v ) { return isfinite( t_v ) ? t_v : NAN; }

static err_t decode( int t_fn, const expr_env_t * t_env, uint8_t t_buf, double t_off, double * t_out ) {

  uint8_t  w   = kDecode[t_fn].width;
  uint16_t len = t_env->bufLens[t_buf];
  if ( isnan( t_off ) || t_off < 0 || t_off + w > len ) {

    return ERR_RANGE;
  }
  const uint8_t * p = t_env->bufs[t_buf] + (size_t)t_off;
  uint32_t        v = 0;
  for ( uint8_t k = 0; k < w; ++k ) {

    v |= (uint32_t)p[kDecode[t_fn].be ? k : w - 1 - k] << ( 8 * ( w - 1 - k ) );
  }
  if ( kDecode[t_fn].sign && w < 4 && ( v & ( 1u << ( 8 * w - 1 ) ) ) ) {

    v |= ~0u << ( 8 * w );
  }
  *t_out = kDecode[t_fn].sign ? (double)(int32_t)v : (double)v;
  return ERR_OK;
}

// crc8 and crc16 (MSB first, as Sensirion and CCITT use them) and crc16r (reflected, LSB first: Modbus uses
// crc16r(buf, 0, n, 0xA001, 0xFFFF)) over count bytes of a buffer from offset.
static err_t crc( const expr_env_t * t_env, uint8_t t_fn, uint8_t t_buf, const double * t_a, double * t_out ) {

  double off = t_a[0], cnt = t_a[1];
  if ( isnan( off ) || isnan( cnt ) || off < 0 || cnt < 0 || off + cnt > t_env->bufLens[t_buf] ) {

    return ERR_RANGE;
  }
  uint32_t        width = FN_CRC8 == t_fn ? 8 : 16, top = 1u << ( width - 1 ), mask = ( 1u << width ) - 1;
  uint32_t        poly = toU32( t_a[2] ) & mask, c = toU32( t_a[3] ) & mask;
  const uint8_t * p    = t_env->bufs[t_buf] + (size_t)off;
  for ( size_t k = 0; k < (size_t)cnt; ++k ) {

    c ^= FN_CRC16R == t_fn ? p[k] : (uint32_t)p[k] << ( width - 8 );
    for ( int b = 0; b < 8; ++b ) {

      c = FN_CRC16R == t_fn ? ( c & 1 ? ( c >> 1 ) ^ poly : c >> 1 ) : ( c & top ? ( c << 1 ) ^ poly : c << 1 ) & mask;
    }
  }
  *t_out = c;
  return ERR_OK;
}

static double signExtend( double t_x, double t_bits ) {

  uint32_t v = toU32( t_x ), n = toU32( t_bits );
  if ( n < 1 || n > 32 ) {

    return NAN;
  }
  if ( n < 32 && ( v & ( 1u << ( n - 1 ) ) ) ) {

    v |= ~0u << n;
  }
  else if ( n < 32 ) {

    v &= ( 1u << n ) - 1;
  }
  return (double)(int32_t)v;
}

static double mathFn( int t_fn, const double * t_a ) {

  switch ( t_fn ) {

    case FN_BITS: {

      uint32_t lsb = toU32( t_a[1] ), cnt = toU32( t_a[2] );
      uint32_t v   = lsb < 32 ? toU32( t_a[0] ) >> lsb : 0;
      return cnt >= 32 ? (double)v : (double)( v & ( ( 1u << cnt ) - 1 ) );
    }
    case FN_SX:    return signExtend( t_a[0], t_a[1] );
    case FN_MIN:   return t_a[0] < t_a[1] ? t_a[0] : t_a[1];
    case FN_MAX:   return t_a[0] > t_a[1] ? t_a[0] : t_a[1];
    case FN_CLAMP: return t_a[0] < t_a[1] ? t_a[1] : t_a[0] > t_a[2] ? t_a[2] : t_a[0];
    case FN_ABS:   return fabs( t_a[0] );
    case FN_FLOOR: return floor( t_a[0] );
    case FN_CEIL:  return ceil( t_a[0] );
    case FN_ROUND: return round( t_a[0] );
    case FN_SQRT:  return sqrt( t_a[0] );
    case FN_POW:   return pow( t_a[0], t_a[1] );
    case FN_EXP:   return exp( t_a[0] );
    case FN_LN:    return log( t_a[0] );
    case FN_LOG10: return log10( t_a[0] );
    case FN_SIN:   return sin( t_a[0] );
    case FN_COS:   return cos( t_a[0] );
    case FN_ATAN2: return atan2( t_a[0], t_a[1] );
    case FN_DEG:   return t_a[0] * 180.0 / kPi;
    case FN_RAD:   return t_a[0] * kPi / 180.0;
    case FN_ISNAN: return isnan( t_a[0] ) ? 1.0 : 0.0;
    case FN_R:     return (double)( ( toU32( t_a[0] ) >> 16 ) & 0xFF );
    case FN_G:     return (double)( ( toU32( t_a[0] ) >> 8 ) & 0xFF );
    case FN_B:     return (double)( toU32( t_a[0] ) & 0xFF );
    default: {  // FN_RGB

      uint32_t c = 0;
      for ( int k = 0; k < 3; ++k ) {

        double v = isnan( t_a[k] ) ? 0 : t_a[k] < 0 ? 0 : t_a[k] > 255 ? 255 : t_a[k];
        c        = ( c << 8 ) | (uint32_t)v;
      }
      return (double)c;
    }
  }
}

// Executes a function call; the numeric arguments are the top entries of the stack, the result replaces them.
static err_t callFn( int t_fn, uint8_t t_buf, const expr_env_t * t_env, double * t_stack, int * t_sp ) {

  int     n    = kFns[t_fn].argc - ( kFns[t_fn].buf ? 1 : 0 );
  double * a   = t_stack + *t_sp - n;
  double   res = NAN;
  err_t    e   = ERR_OK;
  if ( t_fn <= FN_S32LE ) {

    e = decode( t_fn, t_env, t_buf, a[0], &res );
  }
  else if ( FN_LEN == t_fn ) {

    res = t_env->bufLens[t_buf];
  }
  else if ( FN_CRC8 == t_fn || FN_CRC16 == t_fn || FN_CRC16R == t_fn ) {

    e = crc( t_env, t_fn, t_buf, a, &res );
  }
  else {

    res = mathFn( t_fn, a );
  }
  *t_sp -= n;
  t_stack[( *t_sp )++] = res;
  return e;
}

static double binary( uint8_t t_op, double t_a, double t_b ) {

  switch ( t_op ) {

    case OPC_MUL:  return t_a * t_b;
    case OPC_DIV:  return 0.0 == t_b ? NAN : t_a / t_b;
    case OPC_MOD:  return 0.0 == t_b ? NAN : fmod( t_a, t_b );
    case OPC_ADD:  return t_a + t_b;
    case OPC_SUB:  return t_a - t_b;
    case OPC_SHL:  return (double)( toU32( t_a ) << ( toU32( t_b ) & 31 ) );
    case OPC_SHR:  return (double)( toU32( t_a ) >> ( toU32( t_b ) & 31 ) );
    case OPC_LT:   return t_a < t_b;
    case OPC_LE:   return t_a <= t_b;
    case OPC_GT:   return t_a > t_b;
    case OPC_GE:   return t_a >= t_b;
    case OPC_EQ:   return t_a == t_b;
    case OPC_NE:   return !( t_a == t_b );
    case OPC_BAND: return (double)( toU32( t_a ) & toU32( t_b ) );
    case OPC_BXOR: return (double)( toU32( t_a ) ^ toU32( t_b ) );
    default:       return (double)( toU32( t_a ) | toU32( t_b ) );  // OPC_BOR
  }
}

// Executes a jump instruction at t_pc (the distance follows); returns the next pc.
static size_t jump( uint8_t t_op, const uint8_t * t_code, size_t t_pc, double * t_st, int * t_sp ) {

  size_t to = t_pc + 2 + (size_t)( t_code[t_pc] | ( t_code[t_pc + 1] << 8 ) );
  if ( OPC_JMP == t_op ) {

    return to;
  }
  bool truthy = exprTruthy( t_st[*t_sp - 1] );
  if ( OPC_JF != t_op && ( OPC_ANDJ == t_op ) != truthy ) {

    t_st[*t_sp - 1] = truthy ? 1.0 : 0.0;  // decided: false for &&, true for ||
    return to;
  }
  ( *t_sp )--;
  return OPC_JF == t_op && !truthy ? to : t_pc + 2;
}

err_t exprEval( const uint8_t * t_code, size_t t_len, const expr_env_t * t_env, double * t_out ) {

  double st[kExprMaxStack + 1];
  int    sp = 0;
  size_t pc = 0;
  while ( pc < t_len ) {

    uint8_t op = t_code[pc++];
    if ( OPC_CONST == op ) {

      memcpy( &st[sp++], t_code + pc, sizeof( double ) );
      pc += sizeof( double );
    }
    else if ( OPC_LOAD == op ) {

      st[sp++] = t_env->nums[t_code[pc++]];
    }
    else if ( OPC_CALL == op ) {

      err_t e = callFn( t_code[pc], t_code[pc + 1], t_env, st, &sp );
      pc += 2;
      if ( ERR_OK != e ) {

        *t_out = NAN;
        return e;
      }
    }
    else if ( OPC_NEG == op ) st[sp - 1] = -st[sp - 1];
    else if ( OPC_NOT == op ) st[sp - 1] = exprTruthy( st[sp - 1] ) ? 0.0 : 1.0;
    else if ( OPC_BNOT == op ) st[sp - 1] = (double)( ~toU32( st[sp - 1] ) );
    else if ( OPC_BOOL == op ) st[sp - 1] = exprTruthy( st[sp - 1] ) ? 1.0 : 0.0;
    else if ( op >= OPC_JMP ) pc = jump( op, t_code, pc, st, &sp );
    else {

      sp--;
      st[sp - 1] = binary( op, st[sp - 1], st[sp] );
    }
  }
  *t_out = sp ? sanitize( st[sp - 1] ) : NAN;
  return ERR_OK;
}

void exprForEachLoad( const uint8_t * t_code, size_t t_len, void ( *t_visit )( void * t_ctx, uint8_t t_slot ), void * t_ctx ) {

  size_t pc = 0;
  while ( pc < t_len ) {

    uint8_t op = t_code[pc++];
    if ( OPC_CONST == op ) pc += sizeof( double );
    else if ( OPC_LOAD == op ) t_visit( t_ctx, t_code[pc++] );
    else if ( OPC_CALL == op || op >= OPC_JMP ) pc += 2;
  }
}
