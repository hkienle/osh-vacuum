// drv_compile.c – Driver ops → flattened op arrays (PLAN §5.4 steps 2–6): symbol collection, byte templates and
// expressions compiled to bytecode with resolved slots, then static analysis of depth, recursion and time budgets.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "base/expr.h"
#include "base/hexbytes.h"
#include "base/json.h"
#include "base/mem.h"
#include "driver/drv_build.h"
#include "driver/drv_load.h"
#include "graph/node.h"
#include "services/i2cbus.h"
#include "services/spibus.h"
#include "services/uartport.h"

static bool same( const char * t_a, const char * t_b, size_t t_len ) { return strlen( t_a ) == t_len && 0 == strncmp( t_a, t_b, t_len ); }

// ---------------------------------------------------------------- growable arrays

static bool grow( void ** t_arr, size_t t_elem, uint16_t t_count, uint16_t * t_cap ) {

  if ( t_count < *t_cap ) {

    return true;
  }
  uint16_t cap  = (uint16_t)( *t_cap ? *t_cap * 2 : 16 );
  void *   next = memAlloc( (size_t)cap * t_elem, MEM_BIG );
  if ( !next ) {

    return false;
  }
  if ( *t_arr ) {

    memcpy( next, *t_arr, (size_t)t_count * t_elem );
  }
  memFree( *t_arr );
  *t_arr = next;
  *t_cap = cap;
  return true;
}

// ---------------------------------------------------------------- symbols (pass 1)

static int findName( const char ( *t_names )[kDrvNameMax + 1], int t_count, const char * t_s, size_t t_len ) {

  for ( int k = 0; k < t_count; ++k ) {

    if ( same( t_names[k], t_s, t_len ) ) {

      return k;
    }
  }
  return -1;
}

static int findPort( const drv_port_t * t_ports, int t_count, const char * t_s, size_t t_len ) {

  for ( int k = 0; k < t_count; ++k ) {

    if ( same( t_ports[k].id, t_s, t_len ) ) {

      return k;
    }
  }
  return -1;
}

static int findBuf( const drv_model_t * t_m, const char * t_s, size_t t_len ) {

  for ( int k = 0; k < t_m->bufCount; ++k ) {

    if ( same( t_m->bufs[k].name, t_s, t_len ) ) {

      return k;
    }
  }
  return -1;
}

// True if t_name is a parameter or input (not assignable) or any other fixed name.
static bool isFixed( const drv_build_t * t_b, const char * t_name ) {

  size_t n = strlen( t_name );
  return findName( t_b->params, t_b->m->paramCount, t_name, n ) >= 0 || findPort( t_b->m->inputs, t_b->m->inCount, t_name, n ) >= 0;
}

static void addLocal( drv_build_t * t_b, const char * t_name, const char * t_path ) {

  size_t        n = strlen( t_name );
  drv_model_t * m = t_b->m;
  if ( findPort( m->outputs, m->outCount, t_name, n ) >= 0 || findName( t_b->vars, m->varCount, t_name, n ) >= 0 ||
       findName( t_b->locals, m->localCount, t_name, n ) >= 0 ) {

    return;  // output, var or known local
  }
  if ( !nodeIdValid( t_name ) || isFixed( t_b, t_name ) || findBuf( m, t_name, n ) >= 0 ) {

    drvFail( t_b, t_path, 0, "cannot assign to \"%s\" (a parameter, input or buffer, or not a valid name)", t_name );
    return;
  }
  if ( m->localCount >= kDrvMaxLocals ) {

    drvFail( t_b, t_path, 0, "more than %d local names", kDrvMaxLocals );
    return;
  }
  strCopy( t_b->locals[m->localCount++], kDrvNameMax + 1, t_name );
}

// Bytes a byte template produces, 0 if it is malformed (reported by the compiler).
static unsigned templateBytes( const cJSON * t_v ) {

  const char * cur = cJSON_IsString( t_v ) ? t_v->valuestring : "", * why = NULL;
  hex_seg_t    seg;
  unsigned     bytes = 0;
  int          rc;
  while ( ( rc = hexTemplateNext( &cur, cJSON_IsString( t_v ) ? t_v->valuestring : "", &seg, &why ) ) > 0 ) {

    bytes += hexSegWidth( &seg );
  }
  return rc < 0 ? 0 : bytes;
}

// Bytes an op stores in its buffer: "r", "rx" or "max" (rx_until), or the template of "x".
static double readBytes( const cJSON * t_op ) {

  if ( jsonGet( t_op, "x" ) ) return templateBytes( jsonGet( t_op, "x" ) );
  if ( jsonGet( t_op, "rx_until" ) ) return jsonNum( t_op, "max", 0 );
  if ( jsonGet( t_op, "rx" ) ) return jsonNum( t_op, "rx", 0 );
  return jsonNum( t_op, "r", 0 );
}

static void addBuffer( drv_build_t * t_b, const cJSON * t_op, const char * t_path ) {

  const char *  name = jsonStr( t_op, "to", NULL );
  double        r    = readBytes( t_op );
  drv_model_t * m    = t_b->m;
  if ( !name || r < 1 || r > ( DRV_BUS_UART == m->bus ? kUartRxMax : kDrvMaxRead ) ) {

    return;  // reported by the compiler
  }
  int k = findBuf( m, name, strlen( name ) );
  if ( k < 0 && m->bufCount >= kDrvMaxBufs ) {

    drvFail( t_b, t_path, 0, "more than %d buffers", kDrvMaxBufs );
    return;
  }
  if ( k < 0 && ( !nodeIdValid( name ) || isFixed( t_b, name ) ) ) {

    drvFail( t_b, t_path, 0, "\"%.16s\" cannot be a buffer name", name );
    return;
  }
  if ( k < 0 ) {

    k = m->bufCount++;
    strCopy( m->bufs[k].name, sizeof m->bufs[k].name, name );
  }
  m->bufs[k].size = (uint8_t)( r > m->bufs[k].size ? r : m->bufs[k].size );
}

static void collectArray( drv_build_t * t_b, const cJSON * t_arr, const char * t_path );

static void collectOp( drv_build_t * t_b, const cJSON * t_op, const char * t_path ) {

  static const char * const kChildren[] = { "then", "else", "do" };
  char                      path[96];
  const cJSON *             it;
  if ( !cJSON_IsObject( t_op ) ) {

    return;  // reported by the compiler
  }
  if ( jsonGet( t_op, "to" ) ) {

    addBuffer( t_b, t_op, t_path );
  }
  snprintf( path, sizeof path, "%s/set", t_path );
  const cJSON * set = jsonGet( t_op, "set" );
  set               = drvMembers( t_b, set, path, "name → expression" ) ? set : NULL;
  cJSON_ArrayForEach( it, set ) {

    snprintf( path, sizeof path, "%s/set/%.16s", t_path, it->string );
    addLocal( t_b, it->string, path );
  }
  if ( cJSON_IsString( jsonGet( t_op, "as" ) ) ) {

    snprintf( path, sizeof path, "%s/as", t_path );
    addLocal( t_b, jsonGet( t_op, "as" )->valuestring, path );
  }
  if ( jsonGet( t_op, "fb_pages" ) ) {

    addLocal( t_b, "page", t_path );  // the slot is resolved by name when the op is compiled
  }
  for ( size_t k = 0; k < sizeof kChildren / sizeof kChildren[0]; ++k ) {

    snprintf( path, sizeof path, "%s/%s", t_path, kChildren[k] );
    collectArray( t_b, jsonGet( t_op, kChildren[k] ), path );
  }
}

// Op lists nest at most kDrvMaxDepth levels below a sequence; deeper lists are reported once and not entered, so
// recursion stays bounded whatever the file holds.
static bool enterList( drv_build_t * t_b, const char * t_path, bool t_report ) {

  if ( t_b->depth > kDrvMaxDepth ) {

    if ( t_report ) {

      drvFail( t_b, t_path, 0, "ops nest deeper than %d levels (if, until, repeat and call each add one)", kDrvMaxDepth );
    }
    return false;
  }
  t_b->depth++;
  return true;
}

static void collectArray( drv_build_t * t_b, const cJSON * t_arr, const char * t_path ) {

  int           k    = 0;
  const cJSON * list = cJSON_IsArray( t_arr ) ? t_arr : NULL;
  const cJSON * it;
  if ( !list || !enterList( t_b, t_path, true ) ) {

    return;
  }
  cJSON_ArrayForEach( it, list ) {

    char path[96];
    snprintf( path, sizeof path, "%s/%d", t_path, k++ );
    collectOp( t_b, it, path );
  }
  t_b->depth--;
}

// Calls t_fn for every op array of the file with its JSON pointer path.
static void forEachSequence( drv_build_t * t_b, void ( *t_fn )( drv_build_t *, uint16_t, const cJSON *, const char * ) ) {

  const cJSON * r = t_b->root;
  t_fn( t_b, DRV_SEQ_DETECT, jsonGet( r, "detect" ), "/detect" );
  t_fn( t_b, DRV_SEQ_INIT, jsonGet( r, "init" ), "/init" );
  t_fn( t_b, DRV_SEQ_POLL, jsonGet( jsonGet( r, "poll" ), "ops" ), "/poll/ops" );
  t_fn( t_b, DRV_SEQ_WRITE, jsonGet( jsonGet( r, "write" ), "ops" ), "/write/ops" );
  t_fn( t_b, DRV_SEQ_DEINIT, jsonGet( r, "deinit" ), "/deinit" );
  t_fn( t_b, DRV_SEQ_FLUSH, jsonGet( jsonGet( r, "display" ), "flush" ), "/display/flush" );
  for ( uint8_t k = 0; k < t_b->m->namedCount; ++k ) {

    char path[48];
    snprintf( path, sizeof path, "/seq/%s", t_b->named[k] );
    t_fn( t_b, (uint16_t)( DRV_SEQ_NAMED + k ), jsonGet( jsonGet( r, "seq" ), t_b->named[k] ), path );
  }
}

static void collectSeq( drv_build_t * t_b, uint16_t t_seq, const cJSON * t_arr, const char * t_path ) {

  (void)t_seq;
  collectArray( t_b, t_arr, t_path );
}

bool drvCollectSymbols( drv_build_t * t_b ) {

  uint16_t errors = t_b->errors;
  forEachSequence( t_b, collectSeq );
  uint16_t total = 0;
  for ( uint8_t k = 0; k < t_b->m->bufCount; ++k ) {

    t_b->m->bufs[k].offset = (uint8_t)total;
    total                  = (uint16_t)( total + t_b->m->bufs[k].size );
  }
  if ( total > kDrvMaxBufBytes ) {

    drvFail( t_b, "", 0, "buffers need %u bytes, at most %d are allowed", total, kDrvMaxBufBytes );
  }
  t_b->m->bufBytes = total;
  return t_b->errors == errors;
}

// ---------------------------------------------------------------- expressions and templates

static bool resolve( void * t_ctx, const char * t_s, size_t t_len, expr_sym_t * t_sym ) {

  const drv_build_t * b = t_ctx;
  const drv_model_t * m = b->m;
  int                 k;
  t_sym->kind = EXPR_SYM_NUM;
  if ( ( k = findName( b->params, m->paramCount, t_s, t_len ) ) >= 0 ) t_sym->index = (uint8_t)k;
  else if ( b->paramsOnly ) return false;
  else if ( ( k = findPort( m->inputs, m->inCount, t_s, t_len ) ) >= 0 && VAL_TEXT != m->inputs[k].type ) t_sym->index = (uint8_t)( m->inBase + k );
  else if ( ( k = findPort( m->outputs, m->outCount, t_s, t_len ) ) >= 0 ) t_sym->index = (uint8_t)( m->outBase + k );
  else if ( ( k = findName( b->vars, m->varCount, t_s, t_len ) ) >= 0 ) t_sym->index = (uint8_t)( m->varBase + k );
  else if ( ( k = findName( b->locals, m->localCount, t_s, t_len ) ) >= 0 ) t_sym->index = (uint8_t)( m->localBase + k );
  else if ( ( k = findBuf( m, t_s, t_len ) ) >= 0 ) t_sym->kind = EXPR_SYM_BUF, t_sym->index = (uint8_t)k;
  else return false;
  return true;
}

// An allocation failed: the load fails (never a model with a missing expression or template).
static uint16_t outOfMemory( drv_build_t * t_b, const char * t_path ) {

  drvFail( t_b, t_path, 0, "out of memory" );
  return kDrvNone;
}

// Compiles an expression; t_col is the column of its first character in the JSON string (for error positions).
static uint16_t compileExpr( drv_build_t * t_b, const char * t_src, size_t t_len, const char * t_path, int t_col ) {

  uint8_t      code[kExprMaxCode];
  size_t       used = 0;
  expr_error_t err;
  drv_model_t * m = t_b->m;
  if ( ERR_OK != exprCompile( t_src, t_len, resolve, t_b, code, sizeof code, &used, &err ) ) {

    drvFail( t_b, t_path, t_col + err.col - 1, "%s%s", err.msg, t_b->paramsOnly ? " (safe bytes may use parameters only)" : "" );
    return kDrvNone;
  }
  if ( t_b->codeLen + used > t_b->codeCap ) {

    uint32_t  cap  = ( t_b->codeLen + (uint32_t)used ) * 2 + 256;
    uint8_t * next = memAlloc( cap, MEM_BIG );
    if ( !next ) return outOfMemory( t_b, t_path );
    if ( m->code ) memcpy( next, m->code, t_b->codeLen );
    memFree( m->code );
    m->code = next, t_b->codeCap = cap;
  }
  if ( !grow( (void **)&m->exprs, sizeof *m->exprs, t_b->exprCount, &t_b->exprCap ) ) {

    return outOfMemory( t_b, t_path );
  }
  memcpy( m->code + t_b->codeLen, code, used );
  m->exprs[t_b->exprCount] = ( drv_expr_t ){ .off = t_b->codeLen, .len = (uint16_t)used };
  t_b->codeLen += (uint32_t)used;
  return t_b->exprCount++;
}

static uint16_t compileExprJson( drv_build_t * t_b, const cJSON * t_v, const char * t_path ) {

  if ( !cJSON_IsString( t_v ) || !t_v->valuestring[0] ) {

    drvFail( t_b, t_path, 0, "an expression (text) is required" );
    return kDrvNone;
  }
  return compileExpr( t_b, t_v->valuestring, strlen( t_v->valuestring ), t_path, 1 );
}

static bool addSeg( drv_build_t * t_b, const drv_seg_t * t_seg ) {

  if ( !grow( (void **)&t_b->m->segs, sizeof *t_b->m->segs, t_b->segCount, &t_b->segCap ) ) {

    return false;
  }
  t_b->m->segs[t_b->segCount++] = *t_seg;
  return true;
}

// Compiles a byte template ("0E 04 {g(color)} {x:u16be}") into segments; returns the template index.
static uint16_t compileTemplate( drv_build_t * t_b, const cJSON * t_v, const char * t_path ) {

  if ( !cJSON_IsString( t_v ) ) {

    drvFail( t_b, t_path, 0, "a byte template (text such as \"0E 05\") is required" );
    return kDrvNone;
  }
  if ( !grow( (void **)&t_b->m->tpls, sizeof *t_b->m->tpls, t_b->tplCount, &t_b->tplCap ) ) {

    return outOfMemory( t_b, t_path );
  }
  const char * cur = t_v->valuestring, * why = NULL;
  drv_tpl_t    tpl = { .first = t_b->segCount };
  hex_seg_t    seg;
  int          rc;
  unsigned     bytes = 0;
  while ( ( rc = hexTemplateNext( &cur, t_v->valuestring, &seg, &why ) ) > 0 ) {

    drv_seg_t out = { .kind = (uint8_t)seg.kind, .byte = seg.byte, .enc = seg.enc, .expr = kDrvNone };
    if ( HEX_SEG_EXPR == seg.kind ) {

      out.expr = compileExpr( t_b, seg.expr, seg.exprLen, t_path, (int)( seg.expr - t_v->valuestring ) + 1 );
    }
    if ( HEX_SEG_CRC_MODBUS == seg.kind && 0 == bytes ) {

      drvFail( t_b, t_path, seg.col, "{crc:modbus} covers the bytes before it: put it after them" );
      return kDrvNone;
    }
    bytes += hexSegWidth( &seg );
    if ( !addSeg( t_b, &out ) ) return outOfMemory( t_b, t_path );
    tpl.count++;
  }
  if ( rc < 0 ) {

    drvFail( t_b, t_path, seg.col, "%s", why );
    return kDrvNone;
  }
  if ( bytes > kI2cXferMax || 0 == bytes ) {

    drvFail( t_b, t_path, 0, "a transaction writes 1 to 64 bytes (this template: %u)", bytes );
    return kDrvNone;
  }
  tpl.bytes                     = (uint8_t)bytes;
  t_b->m->tpls[t_b->tplCount] = tpl;
  return t_b->tplCount++;
}

// ---------------------------------------------------------------- ops

enum { kOnI2c = 1, kOnSpi = 2, kOnUart = 4, kOnAll = 7 };

typedef struct {
  const char * verb;
  uint8_t      kind;
  const char * keys;   // allowed keys, space separated
  uint8_t      buses;  // kOn… mask
} op_spec_t;

static const op_spec_t kSpecs[] = {
  { "w", DRV_OP_XFER, " w r to at dc ", kOnI2c | kOnSpi },
  { "r", DRV_OP_XFER, " r to at w dc ", kOnI2c | kOnSpi },
  { "writes", DRV_OP_WRITES, " writes at dc ", kOnI2c | kOnSpi },
  { "x", DRV_OP_X, " x to dc ", kOnSpi },
  { "tx", DRV_OP_TX, " tx ", kOnUart },
  { "rx", DRV_OP_RX, " rx to timeout_ms ", kOnUart },
  { "rx_until", DRV_OP_RX, " rx_until max to timeout_ms ", kOnUart },
  { "rx_flush", DRV_OP_RX_FLUSH, " rx_flush ", kOnUart },
  { "wait", DRV_OP_WAIT, " wait ", kOnAll },
  { "set", DRV_OP_SET, " set ", kOnAll },
  { "check", DRV_OP_CHECK, " check else ", kOnAll },
  { "if", DRV_OP_IF, " if then else ", kOnAll },
  { "until", DRV_OP_UNTIL, " until do timeout every ", kOnAll },
  { "repeat", DRV_OP_REPEAT, " repeat as do ", kOnAll },
  { "call", DRV_OP_CALL, " call ", kOnAll },
  { "fb", DRV_OP_FB, " fb ", kOnI2c | kOnSpi },
  { "fb_pages", DRV_OP_FB_PAGES, " fb_pages ", kOnI2c | kOnSpi },
};

static const char * busName( const drv_model_t * t_m ) { return DRV_BUS_SPI == t_m->bus ? "SPI" : DRV_BUS_UART == t_m->bus ? "UART" : "I2C"; }

static drv_block_t compileBlock( drv_build_t * t_b, const cJSON * t_arr, const char * t_path );

static void child( drv_build_t * t_b, const cJSON * t_op, const char * t_key, const char * t_path, drv_block_t * t_out, bool t_required ) {

  char path[96];
  snprintf( path, sizeof path, "%s/%s", t_path, t_key );
  const cJSON * arr = jsonGet( t_op, t_key );
  if ( !arr && !t_required ) {

    *t_out = ( drv_block_t ){ 0, 0 };
    return;
  }
  *t_out = compileBlock( t_b, arr, path );
}

// The D/C level of an SPI op: "dc" 0 or 1 (default 0, commands) with a D/C line, -1 without one.
static int8_t dcLevel( drv_build_t * t_b, const cJSON * t_op, const char * t_path ) {

  const cJSON * dc = jsonGet( t_op, "dc" );
  if ( DRV_BUS_SPI != t_b->m->bus || !t_b->m->spi.dc ) {

    if ( dc ) drvFail( t_b, t_path, 0, "\"dc\" needs an SPI driver with a D/C line (\"spi\": { \"dc\": \"io2\" })" );
    return -1;
  }
  if ( dc && !( jsonIsInt( dc ) && ( 0 == dc->valueint || 1 == dc->valueint ) ) ) {

    drvFail( t_b, t_path, 0, "\"dc\" is 0 (command) or 1 (data)" );
  }
  return (int8_t)( jsonIsInt( dc ) && 1 == dc->valueint );
}

static uint8_t auxIndex( drv_build_t * t_b, const cJSON * t_op, const char * t_path ) {

  const cJSON * at = jsonGet( t_op, "at" );
  uint8_t       a  = 0;
  if ( !at ) {

    return 0;
  }
  if ( DRV_BUS_I2C != t_b->m->bus ) {

    drvFail( t_b, t_path, 0, "\"at\" is an I2C address; this driver uses %s", busName( t_b->m ) );
    return 0;
  }
  for ( uint8_t k = 0; drvParseAddr( at, &a ) && k < t_b->m->auxCount; ++k ) {

    if ( t_b->m->aux[k] == a ) {

      return (uint8_t)( k + 1 );
    }
  }
  drvFail( t_b, t_path, 0, "\"at\" must be one of the driver's aux addresses" );
  return 0;
}

static void opXfer( drv_build_t * t_b, const cJSON * t_op, drv_op_t * t_o, const char * t_path ) {

  char          path[100];
  const cJSON * r = jsonGet( t_op, "r" );
  t_o->tpl        = kDrvNone;
  if ( jsonGet( t_op, "w" ) ) {

    snprintf( path, sizeof path, "%s/w", t_path );
    t_o->tpl = compileTemplate( t_b, jsonGet( t_op, "w" ), path );
  }
  t_o->at = auxIndex( t_b, t_op, t_path );
  t_o->dc = dcLevel( t_b, t_op, t_path );
  if ( !r ) {

    if ( jsonGet( t_op, "to" ) ) drvFail( t_b, t_path, 0, "\"to\" needs \"r\"" );
    return;
  }
  const char * to = jsonStr( t_op, "to", "" );
  int          k  = findBuf( t_b->m, to, strlen( to ) );
  if ( !jsonIsInt( r ) || r->valueint < 1 || r->valueint > kDrvMaxRead || k < 0 ) {

    drvFail( t_b, t_path, 0, "a read needs \"r\": 1 to %d bytes and \"to\": a buffer name", kDrvMaxRead );
    return;
  }
  t_o->rlen = (uint8_t)r->valueint;
  t_o->buf  = (uint8_t)k;
}

static bool msMember( drv_build_t * t_b, const cJSON * t_op, const char * t_key, const char * t_path, double t_max, uint32_t * t_us );

// The target buffer of an op that stores what it receives; false (and a problem) without one.
static bool target( drv_build_t * t_b, const cJSON * t_op, drv_op_t * t_o, const char * t_path ) {

  const char * to = jsonStr( t_op, "to", "" );
  int          k  = findBuf( t_b->m, to, strlen( to ) );
  if ( k < 0 ) {

    drvFail( t_b, t_path, 0, "\"to\" must name the buffer that receives the bytes" );
    return false;
  }
  t_o->buf = (uint8_t)k;
  return true;
}

static void opX( drv_build_t * t_b, const cJSON * t_op, drv_op_t * t_o, const char * t_path ) {

  char path[100];
  snprintf( path, sizeof path, "%s/x", t_path );
  t_o->tpl = compileTemplate( t_b, jsonGet( t_op, "x" ), path );
  t_o->dc  = dcLevel( t_b, t_op, t_path );
  if ( kDrvNone != t_o->tpl && target( t_b, t_op, t_o, t_path ) ) {

    t_o->rlen = t_b->m->tpls[t_o->tpl].bytes;
  }
}

static void opTx( drv_build_t * t_b, const cJSON * t_op, drv_op_t * t_o, const char * t_path ) {

  char path[100];
  snprintf( path, sizeof path, "%s/tx", t_path );
  t_o->tpl = compileTemplate( t_b, jsonGet( t_op, "tx" ), path );
}

static void opRx( drv_build_t * t_b, const cJSON * t_op, drv_op_t * t_o, const char * t_path ) {

  const cJSON * until = jsonGet( t_op, "rx_until" );
  const cJSON * n     = until ? jsonGet( t_op, "max" ) : jsonGet( t_op, "rx" );
  uint8_t       end   = 0;
  size_t        ends  = 0;
  t_o->until          = -1;
  if ( until && !( cJSON_IsString( until ) && hexParse( until->valuestring, &end, NULL, 1, &ends ) && 1 == ends ) ) {

    drvFail( t_b, t_path, 0, "\"rx_until\" is the end byte in hex, such as \"0A\"" );
  }
  if ( !jsonIsInt( n ) || n->valueint < 1 || n->valueint > kUartRxMax ) {

    drvFail( t_b, t_path, 0, "%s must be 1 to %d bytes", until ? "\"max\"" : "\"rx\"", kUartRxMax );
    return;
  }
  t_o->rlen  = (uint8_t)n->valueint;
  t_o->until = until ? end : -1;
  t_o->us    = 100000;
  if ( jsonGet( t_op, "timeout_ms" ) ) {

    msMember( t_b, t_op, "timeout_ms", t_path, 2000, &t_o->us );
  }
  target( t_b, t_op, t_o, t_path );
}

static void opWrites( drv_build_t * t_b, const cJSON * t_op, drv_op_t * t_o, const char * t_path ) {

  const cJSON * list = jsonGet( t_op, "writes" );
  int           k    = 0;
  const cJSON * it;
  t_o->tpl = t_b->tplCount;
  t_o->at  = auxIndex( t_b, t_op, t_path );
  t_o->dc  = dcLevel( t_b, t_op, t_path );
  if ( !cJSON_IsArray( list ) || 0 == cJSON_GetArraySize( list ) ) {

    drvFail( t_b, t_path, 0, "\"writes\" is a list of byte templates" );
    return;
  }
  cJSON_ArrayForEach( it, list ) {

    char path[100];
    snprintf( path, sizeof path, "%s/writes/%d", t_path, k++ );
    compileTemplate( t_b, it, path );
  }
  t_o->n = (uint16_t)k;
}

// Milliseconds member → microseconds; false (and a problem) if missing or out of range.
static bool msMember( drv_build_t * t_b, const cJSON * t_op, const char * t_key, const char * t_path, double t_max, uint32_t * t_us ) {

  const cJSON * v = jsonGet( t_op, t_key );
  if ( !cJSON_IsNumber( v ) || v->valuedouble <= 0 || v->valuedouble > t_max ) {

    drvFail( t_b, t_path, 0, "\"%s\" must be a number of milliseconds above 0 and up to %g", t_key, t_max );
    return false;
  }
  *t_us = (uint32_t)lround( v->valuedouble * 1000.0 );
  return true;
}

static void opSet( drv_build_t * t_b, const cJSON * t_op, drv_op_t * t_o, const char * t_path ) {

  const cJSON * it;
  const cJSON * set     = jsonGet( t_op, "set" );
  const cJSON * members = cJSON_IsObject( set ) ? set : NULL;  // anything else was reported while collecting
  t_o->expr             = t_b->setCount;
  cJSON_ArrayForEach( it, members ) {

    char       path[100];
    expr_sym_t sym = { 0, 0 };
    snprintf( path, sizeof path, "%s/set/%.16s", t_path, it->string );
    if ( !resolve( t_b, it->string, strlen( it->string ), &sym ) || EXPR_SYM_NUM != sym.kind || sym.index < t_b->m->outBase ) {

      continue;  // reported while collecting symbols
    }
    uint16_t e = compileExprJson( t_b, it, path );
    if ( !grow( (void **)&t_b->m->sets, sizeof *t_b->m->sets, t_b->setCount, &t_b->setCap ) ) {

      outOfMemory( t_b, path );
      return;
    }
    t_b->m->sets[t_b->setCount++] = ( drv_set_t ){ .slot = sym.index, .expr = e };
  }
  t_o->n = (uint16_t)( t_b->setCount - t_o->expr );
  if ( 0 == t_o->n && cJSON_IsObject( set ) && cJSON_GetArraySize( set ) == 0 ) {

    drvFail( t_b, t_path, 0, "\"set\" needs at least one assignment" );
  }
}

static void opCond( drv_build_t * t_b, const cJSON * t_op, drv_op_t * t_o, const char * t_path, const char * t_key ) {

  char path[100];
  snprintf( path, sizeof path, "%s/%s", t_path, t_key );
  t_o->expr = compileExprJson( t_b, jsonGet( t_op, t_key ), path );
  switch ( t_o->kind ) {

    case DRV_OP_CHECK:
      t_o->msg = cJSON_IsString( jsonGet( t_op, "else" ) ) ? drvAddString( t_b, jsonGet( t_op, "else" )->valuestring ) : kDrvNone;
      break;
    case DRV_OP_IF:
      child( t_b, t_op, "then", t_path, &t_o->a, false );
      child( t_b, t_op, "else", t_path, &t_o->b, false );
      break;
    default:  // until
      child( t_b, t_op, "do", t_path, &t_o->a, true );
      msMember( t_b, t_op, "timeout", t_path, 2000, &t_o->us );
      t_o->everyUs = 1000;
      if ( jsonGet( t_op, "every" ) ) msMember( t_b, t_op, "every", t_path, 1000, &t_o->everyUs );
      if ( t_o->everyUs > t_o->us ) {

        drvFail( t_b, t_path, 0, "\"every\" must not be longer than \"timeout\"" );
      }
  }
}

static void opRepeat( drv_build_t * t_b, const cJSON * t_op, drv_op_t * t_o, const char * t_path ) {

  const cJSON * n = jsonGet( t_op, "repeat" );
  if ( !jsonIsInt( n ) || n->valueint < 1 || n->valueint > kDrvMaxRepeat ) {

    drvFail( t_b, t_path, 0, "\"repeat\" must be a count from 1 to %d", kDrvMaxRepeat );
  }
  t_o->n    = jsonIsInt( n ) ? (uint16_t)n->valueint : 0;
  t_o->slot = 0xFF;
  if ( cJSON_IsString( jsonGet( t_op, "as" ) ) ) {

    const char * as = jsonGet( t_op, "as" )->valuestring;
    int          k  = findName( t_b->locals, t_b->m->localCount, as, strlen( as ) );
    t_o->slot       = k >= 0 ? (uint8_t)( t_b->m->localBase + k ) : 0xFF;
    if ( k < 0 ) {

      drvFail( t_b, t_path, 0, "\"as\" must name a local counter, not the output or var \"%.16s\"", as );
    }
  }
  child( t_b, t_op, "do", t_path, &t_o->a, true );
}

static void opCall( drv_build_t * t_b, const cJSON * t_op, drv_op_t * t_o, const char * t_path ) {

  const char * name = jsonStr( t_op, "call", "" );
  int          k    = findName( t_b->named, t_b->m->namedCount, name, strlen( name ) );
  if ( k < 0 ) {

    drvFail( t_b, t_path, 0, "no sequence \"%.16s\" in \"seq\"", name );
    return;
  }
  t_o->n = (uint16_t)( DRV_SEQ_NAMED + k );
}

// fb_pages counts in "page": a local, or an output or var of that name.
static void pageSlot( drv_build_t * t_b, drv_op_t * t_o, const char * t_path ) {

  expr_sym_t page = { 0, 0 };
  if ( !resolve( t_b, "page", 4, &page ) || EXPR_SYM_NUM != page.kind || page.index < t_b->m->outBase ) {

    drvFail( t_b, t_path, 0, "\"fb_pages\" counts in \"page\", which must be free to assign" );
    return;
  }
  t_o->slot = page.index;
}

// SPI: pixel data goes with D/C high and needs no prefix; "chunk" (optional) splits it into transactions.
static void opFbSpi( drv_build_t * t_b, const cJSON * t_fb, drv_op_t * t_o, const char * t_path ) {

  const char *  verb  = DRV_OP_FB == t_o->kind ? "fb" : "fb_pages";
  const cJSON * chunk = jsonGet( t_fb, "chunk" );
  char          path[100];
  const cJSON * it;
  cJSON_ArrayForEach( it, t_fb ) {

    if ( 0 != strcmp( it->string, "chunk" ) && ( DRV_OP_FB == t_o->kind || 0 != strcmp( it->string, "cmd" ) ) ) {

      drvFail( t_b, t_path, 0, "unknown key \"%.20s\" in \"%s\" (an SPI display sends pixel data with D/C high: no prefix)",
               it->string, verb );
    }
  }
  if ( !t_b->m->spi.dc ) {

    drvFail( t_b, t_path, 0, "framebuffer ops on SPI need a D/C line (\"spi\": { \"dc\": \"io2\" })" );
  }
  if ( chunk && ( !jsonIsInt( chunk ) || chunk->valuedouble < 1 || chunk->valuedouble > 4096 ) ) {

    drvFail( t_b, t_path, 0, "\"chunk\" must be 1 to 4096 bytes" );
  }
  if ( chunk && DRV_LAYOUT_RGB565 == t_b->m->display.layout ) {

    drvFail( t_b, t_path, 0, "rgb565 sends one row per transaction: no \"chunk\"" );
  }
  if ( DRV_OP_FB_PAGES == t_o->kind && DRV_LAYOUT_RGB565 == t_b->m->display.layout ) {

    drvFail( t_b, t_path, 0, "rgb565 displays use \"fb\", not \"fb_pages\"" );
  }
  t_o->n  = jsonIsInt( chunk ) && chunk->valuedouble >= 1 && chunk->valuedouble <= 4096 ? (uint16_t)chunk->valueint : 0;
  t_o->dc = 0;  // the page command; the data goes with D/C high
  if ( DRV_OP_FB_PAGES == t_o->kind ) {

    snprintf( path, sizeof path, "%s/fb_pages/cmd", t_path );
    t_o->tpl = compileTemplate( t_b, jsonGet( t_fb, "cmd" ), path );
    pageSlot( t_b, t_o, t_path );
  }
}

static void opFb( drv_build_t * t_b, const cJSON * t_op, drv_op_t * t_o, const char * t_path ) {

  const cJSON * fb    = jsonGet( t_op, DRV_OP_FB == t_o->kind ? "fb" : "fb_pages" );
  const cJSON * chunk = jsonGet( fb, "chunk" );
  char          path[100];
  if ( !t_b->m->isDisplay || !cJSON_IsObject( fb ) ) {

    drvFail( t_b, t_path, 0, "framebuffer ops need a \"display\" profile and an object" );
    return;
  }
  if ( DRV_BUS_SPI == t_b->m->bus ) {

    opFbSpi( t_b, fb, t_o, t_path );
    return;
  }
  snprintf( path, sizeof path, "%s/%s/prefix", t_path, DRV_OP_FB == t_o->kind ? "fb" : "fb_pages" );
  t_o->tpl2 = compileTemplate( t_b, jsonGet( fb, "prefix" ), path );
  // checked as a double before narrowing: 65537 must not become 1
  t_o->n = jsonIsInt( chunk ) && chunk->valuedouble >= 1 && chunk->valuedouble <= kI2cXferMax ? (uint16_t)chunk->valueint : 0;
  if ( DRV_OP_FB_PAGES == t_o->kind ) {

    snprintf( path, sizeof path, "%s/fb_pages/cmd", t_path );
    t_o->tpl = compileTemplate( t_b, jsonGet( fb, "cmd" ), path );
    pageSlot( t_b, t_o, t_path );
  }
  unsigned prefix = kDrvNone != t_o->tpl2 ? t_b->m->tpls[t_o->tpl2].bytes : 0;
  if ( t_o->n < 1 || prefix + t_o->n > kI2cXferMax ) {

    drvFail( t_b, t_path, 0, "\"chunk\" must be at least 1, and prefix + chunk at most 64 bytes" );
  }
}

static const op_spec_t * opSpec( const char * t_verb ) {

  for ( size_t k = 0; k < sizeof kSpecs / sizeof kSpecs[0]; ++k ) {

    if ( 0 == strcmp( kSpecs[k].verb, t_verb ) ) {

      return &kSpecs[k];
    }
  }
  return NULL;
}

// True if t_word is one of the space-separated words of t_list (whole words only: "r to" is not a key).
static bool hasWord( const char * t_list, const char * t_word ) {

  size_t n = strlen( t_word );
  for ( const char * w = t_list; *w; ) {

    w += strspn( w, " " );
    size_t len = strcspn( w, " " );
    if ( len && len == n && 0 == strncmp( w, t_word, n ) ) {

      return true;
    }
    w += len;
  }
  return false;
}

static bool checkKeys( drv_build_t * t_b, const cJSON * t_op, const op_spec_t * t_spec, const char * t_path ) {

  const cJSON * it;
  cJSON_ArrayForEach( it, t_op ) {

    if ( !hasWord( t_spec->keys, it->string ) ) {

      drvFail( t_b, t_path, 0, "unknown key \"%.20s\" in a \"%s\" op", it->string, t_spec->verb );
      return false;
    }
  }
  return true;
}

static void compileOp( drv_build_t * t_b, const cJSON * t_op, uint16_t t_index, const char * t_path ) {

  const op_spec_t * spec = cJSON_IsObject( t_op ) && t_op->child ? opSpec( t_op->child->string ) : NULL;
  drv_op_t *        o    = &t_b->m->ops[t_index];
  if ( !spec ) {

    drvFail( t_b, t_path, 0, "an op is an object whose first key is the verb (w, r, writes, x, tx, rx, rx_until, rx_flush, "
                             "wait, set, check, if, until, repeat, call, fb, fb_pages)" );
    return;
  }
  o->kind  = spec->kind;
  o->path  = drvAddString( t_b, t_path );
  bool sends = DRV_OP_TX == spec->kind || DRV_OP_X == spec->kind || DRV_OP_WRITES == spec->kind || DRV_OP_FB == spec->kind ||
               DRV_OP_FB_PAGES == spec->kind || ( DRV_OP_XFER == spec->kind && jsonGet( t_op, "w" ) );
  t_b->m->commands = t_b->m->commands || ( sends && DRV_BUS_I2C != t_b->m->bus );
  o->tpl = o->tpl2 = o->expr = o->msg = kDrvNone;
  o->dc    = -1;
  o->until = -1;
  if ( !( spec->buses & ( 1u << t_b->m->bus ) ) ) {

    drvFail( t_b, t_path, 0, "\"%s\" is not an op of %s drivers (I2C and SPI: w, r, writes; SPI also x; UART: tx, rx, "
                             "rx_until, rx_flush)", spec->verb, busName( t_b->m ) );
    return;
  }
  if ( !checkKeys( t_b, t_op, spec, t_path ) ) {

    return;
  }
  switch ( spec->kind ) {

    case DRV_OP_XFER: opXfer( t_b, t_op, o, t_path ); break;
    case DRV_OP_WRITES: opWrites( t_b, t_op, o, t_path ); break;
    case DRV_OP_WAIT: msMember( t_b, t_op, "wait", t_path, 2000, &o->us ); break;
    case DRV_OP_SET: opSet( t_b, t_op, o, t_path ); break;
    case DRV_OP_CHECK: opCond( t_b, t_op, o, t_path, "check" ); break;
    case DRV_OP_IF: opCond( t_b, t_op, o, t_path, "if" ); break;
    case DRV_OP_UNTIL: opCond( t_b, t_op, o, t_path, "until" ); break;
    case DRV_OP_REPEAT: opRepeat( t_b, t_op, o, t_path ); break;
    case DRV_OP_CALL: opCall( t_b, t_op, o, t_path ); break;
    case DRV_OP_X: opX( t_b, t_op, o, t_path ); break;
    case DRV_OP_TX: opTx( t_b, t_op, o, t_path ); break;
    case DRV_OP_RX: opRx( t_b, t_op, o, t_path ); break;
    case DRV_OP_RX_FLUSH:
      if ( !cJSON_IsTrue( jsonGet( t_op, "rx_flush" ) ) ) drvFail( t_b, t_path, 0, "\"rx_flush\" is true" );
      break;
    default: opFb( t_b, t_op, o, t_path ); break;
  }
}

static drv_block_t compileBlock( drv_build_t * t_b, const cJSON * t_arr, const char * t_path ) {

  drv_block_t blk = { t_b->m->opCount, 0 };
  int         n   = cJSON_IsArray( t_arr ) ? cJSON_GetArraySize( t_arr ) : -1;
  if ( n < 0 || t_b->m->opCount + n > kDrvMaxOps ) {

    drvFail( t_b, t_path, 0, n < 0 ? "an op list is required here" : "more than %d ops in the driver", kDrvMaxOps );
    return blk;
  }
  if ( !enterList( t_b, t_path, false ) ) {

    return blk;  // too deep: reported while collecting
  }
  blk.count = (uint16_t)n;
  t_b->m->opCount = (uint16_t)( t_b->m->opCount + n );  // reserve the block; nested blocks follow it
  int           k = 0;
  const cJSON * it;
  cJSON_ArrayForEach( it, t_arr ) {

    char path[96];
    snprintf( path, sizeof path, "%s/%d", t_path, k );
    compileOp( t_b, it, (uint16_t)( blk.first + k++ ), path );
  }
  t_b->depth--;
  return blk;
}

static void compileSeq( drv_build_t * t_b, uint16_t t_seq, const cJSON * t_arr, const char * t_path ) {

  if ( !t_arr ) {

    return;
  }
  t_b->m->seqs[t_seq]   = compileBlock( t_b, t_arr, t_path );
  t_b->m->hasSeq[t_seq] = true;
}

// An actuator's safe bytes: one write (I2C to the node's address, SPI with D/C low) or send (UART) per template, built
// from parameters only, so the host can send them without running any sequence.
static void compileSafe( drv_build_t * t_b ) {

  const cJSON * safe = jsonGet( jsonGet( t_b->root, "actuator" ), "safe" );
  drv_model_t * m    = t_b->m;
  if ( !m->actuator || !cJSON_IsArray( safe ) ) {

    return;
  }
  char          path[32];
  const cJSON * it;
  t_b->paramsOnly = true;
  cJSON_ArrayForEach( it, safe ) {

    if ( m->safeCount == kDrvMaxSafe ) {

      break;  // reported by the loader
    }
    snprintf( path, sizeof path, "/actuator/safe/%u", (unsigned)m->safeCount );
    m->safeTpl[m->safeCount]  = compileTemplate( t_b, it, path );
    m->safePath[m->safeCount] = drvAddString( t_b, path + 1 );
    m->safeCount++;
  }
  t_b->paramsOnly = false;
}

void drvCompileSequences( drv_build_t * t_b ) {

  t_b->m->ops = memCalloc( (size_t)kDrvMaxOps * sizeof *t_b->m->ops, MEM_BIG );
  if ( !t_b->m->ops ) {

    drvFail( t_b, "", 0, "out of memory" );
    return;
  }
  forEachSequence( t_b, compileSeq );
  compileSafe( t_b );
  t_b->m->exprCount = t_b->exprCount;
  t_b->m->tplCount  = t_b->tplCount;
  drv_op_t * exact = memAlloc( ( t_b->m->opCount ? t_b->m->opCount : 1 ) * sizeof *exact, MEM_BIG );
  if ( exact ) {

    memcpy( exact, t_b->m->ops, t_b->m->opCount * sizeof *exact );
    memFree( t_b->m->ops );
    t_b->m->ops = exact;
  }
}

// ---------------------------------------------------------------- static analysis

enum {
  kXferOverheadUs = 100,  // per I2C transaction besides the clocks: driver call, START, STOP, gaps
  kSpiOverheadUs  = 30,   // per SPI transaction: driver call, chip select, DMA set-up
  kUartOverheadUs = 50,   // per UART call
};

typedef struct {
  uint32_t hz;      // bus clock the durations are computed for
  bool     report;  // add problems (only the run at the driver's own speed does)
  uint8_t  state[DRV_SEQ_NAMED + kDrvMaxNamed];  // 0 = not visited, 1 = in progress, 2 = done
  uint8_t  level;                                // nesting of the op being analysed, calls included
  uint8_t  depth[DRV_SEQ_NAMED + kDrvMaxNamed];
  uint64_t us[DRV_SEQ_NAMED + kDrvMaxNamed];
} analysis_t;

static void analyseBlock( drv_build_t * t_b, analysis_t * t_a, drv_block_t t_blk, uint8_t * t_depth, uint64_t * t_us );

static void analyseSeq( drv_build_t * t_b, analysis_t * t_a, uint16_t t_seq ) {

  if ( 2 == t_a->state[t_seq] ) {

    return;
  }
  t_a->state[t_seq] = 1;
  analyseBlock( t_b, t_a, t_b->m->seqs[t_seq], &t_a->depth[t_seq], &t_a->us[t_seq] );
  t_a->state[t_seq] = 2;
}

static unsigned tplBytes( const drv_model_t * t_m, uint16_t t_tpl ) { return kDrvNone != t_tpl ? t_m->tpls[t_tpl].bytes : 0; }

// One transaction writing t_w and reading t_r bytes: nine clocks per byte (8 bits + ACK), the address byte before
// the write and again before the read, plus the fixed overhead.
static uint64_t xferUs( const analysis_t * t_a, unsigned t_w, unsigned t_r ) {

  unsigned bytes = ( t_w || !t_r ? 1u + t_w : 0u ) + ( t_r ? 1u + t_r : 0u );
  return kXferOverheadUs + ( 9ull * bytes * 1000000ull + t_a->hz - 1u ) / t_a->hz;
}

// One SPI transaction of t_n bytes at the driver's clock.
static uint64_t spiUs( const drv_model_t * t_m, unsigned t_n ) {

  return kSpiOverheadUs + ( 8ull * t_n * 1000000ull + t_m->spi.hz - 1u ) / t_m->spi.hz;
}

// SPI pixel data of t_n bytes in transactions of t_chunk (0 = one).
static uint64_t spiDataUs( const drv_model_t * t_m, unsigned t_n, unsigned t_chunk ) {

  unsigned count = t_chunk ? ( t_n + t_chunk - 1u ) / t_chunk : 1u;
  return count * (uint64_t)kSpiOverheadUs + ( 8ull * t_n * 1000000ull + t_m->spi.hz - 1u ) / t_m->spi.hz;
}

// Worst case of a framebuffer op: every chunk full.
static uint64_t fbUs( const drv_model_t * t_m, const analysis_t * t_a, const drv_op_t * t_o ) {

  unsigned chunk = t_o->n ? t_o->n : 1;
  unsigned pages = t_m->display.height / 8u;
  if ( DRV_BUS_SPI == t_m->bus && DRV_LAYOUT_RGB565 == t_m->display.layout ) {

    return t_m->display.height * spiUs( t_m, 2u * t_m->display.width );
  }
  if ( DRV_BUS_SPI == t_m->bus && DRV_OP_FB == t_o->kind ) {

    return spiDataUs( t_m, (unsigned)t_m->display.width * pages, t_o->n );
  }
  if ( DRV_BUS_SPI == t_m->bus ) {

    return pages * ( spiUs( t_m, tplBytes( t_m, t_o->tpl ) ) + spiDataUs( t_m, t_m->display.width, t_o->n ) );
  }
  uint64_t data  = xferUs( t_a, tplBytes( t_m, t_o->tpl2 ) + chunk, 0 );
  if ( DRV_OP_FB == t_o->kind ) {

    return data * ( ( (unsigned)t_m->display.width * pages + chunk - 1 ) / chunk );
  }
  return pages * ( xferUs( t_a, tplBytes( t_m, t_o->tpl ), 0 ) + data * ( ( t_m->display.width + chunk - 1u ) / chunk ) );
}

// One transaction writing t_w and reading t_r bytes on the driver's bus (I2C or SPI).
static uint64_t transactUs( const drv_model_t * t_m, const analysis_t * t_a, unsigned t_w, unsigned t_r ) {

  return DRV_BUS_SPI == t_m->bus ? spiUs( t_m, t_w + t_r ) : xferUs( t_a, t_w, t_r );
}

static uint64_t busUs( const drv_model_t * t_m, const analysis_t * t_a, const drv_op_t * t_o ) {

  uint64_t us     = 0;
  uint32_t byteUs = DRV_BUS_UART == t_m->bus ? ( ( 1u + t_m->uart.dataBits + ( 'N' != t_m->uart.parity ) + t_m->uart.stopBits ) * 1000000u +
                                                 t_m->uart.baud - 1u ) / t_m->uart.baud
                                             : 0;
  switch ( t_o->kind ) {

    case DRV_OP_XFER: return transactUs( t_m, t_a, tplBytes( t_m, t_o->tpl ), t_o->rlen );
    case DRV_OP_WRITES:
      for ( uint16_t k = 0; k < t_o->n; ++k ) {

        us += transactUs( t_m, t_a, tplBytes( t_m, (uint16_t)( t_o->tpl + k ) ), 0 );
      }
      return us;
    case DRV_OP_X: return spiUs( t_m, tplBytes( t_m, t_o->tpl ) );
    case DRV_OP_TX: return kUartOverheadUs + (uint64_t)byteUs * tplBytes( t_m, t_o->tpl );
    case DRV_OP_RX: return kUartOverheadUs + t_o->us;  // a device that never answers: the whole timeout
    case DRV_OP_RX_FLUSH: return kUartOverheadUs;
    default: return fbUs( t_m, t_a, t_o );
  }
}

static bool opNests( const drv_op_t * t_o ) {

  return DRV_OP_CALL == t_o->kind || DRV_OP_IF == t_o->kind || DRV_OP_UNTIL == t_o->kind || DRV_OP_REPEAT == t_o->kind;
}

static void analyseOp( drv_build_t * t_b, analysis_t * t_a, const drv_op_t * t_o, uint8_t * t_depth, uint64_t * t_us ) {

  if ( opNests( t_o ) && t_a->level >= kDrvMaxDepth ) {

    // Too deep (reported at the sequence): not entered, so a chain of calls cannot run the analysis deep into the
    // link task's stack.
    *t_depth = kDrvMaxDepth + 1;
    return;
  }
  uint8_t  da = 0, db = 0;
  uint64_t ua = 0, ub = 0;
  t_a->level += opNests( t_o );
  switch ( t_o->kind ) {

    case DRV_OP_XFER:
    case DRV_OP_WRITES:
    case DRV_OP_FB:
    case DRV_OP_FB_PAGES:
    case DRV_OP_X:
    case DRV_OP_TX:
    case DRV_OP_RX:
    case DRV_OP_RX_FLUSH: *t_us += busUs( t_b->m, t_a, t_o ); return;
    case DRV_OP_WAIT: *t_us += t_o->us; return;
    case DRV_OP_CALL:
      if ( 1 == t_a->state[t_o->n] ) {

        if ( t_a->report ) {

          drvFail( t_b, drvStr( t_b->m, t_o->path ), 0, "recursive call of \"%s\"", drvSeqName( t_b->m, t_o->n ) );
        }
        t_a->level--;
        return;
      }
      analyseSeq( t_b, t_a, t_o->n );
      da = t_a->depth[t_o->n], ua = t_a->us[t_o->n];
      break;
    case DRV_OP_IF:
      analyseBlock( t_b, t_a, t_o->b, &db, &ub );
      /* fall through */
    case DRV_OP_UNTIL:
    case DRV_OP_REPEAT: analyseBlock( t_b, t_a, t_o->a, &da, &ua ); break;
    default: return;
  }
  t_a->level--;
  uint8_t d = (uint8_t)( 1 + ( da > db ? da : db ) );
  *t_depth  = d > *t_depth ? d : *t_depth;
  // until: polls until its timeout has passed, then one more body and the wait in progress may still follow
  *t_us += DRV_OP_REPEAT == t_o->kind  ? ua * t_o->n
           : DRV_OP_UNTIL == t_o->kind ? ua + t_o->us + t_o->everyUs
                                       : ( ua > ub ? ua : ub );
}

static void analyseBlock( drv_build_t * t_b, analysis_t * t_a, drv_block_t t_blk, uint8_t * t_depth, uint64_t * t_us ) {

  for ( uint16_t k = 0; k < t_blk.count; ++k ) {

    analyseOp( t_b, t_a, &t_b->m->ops[t_blk.first + k], t_depth, t_us );
  }
}

static const uint32_t kBudgetMs[] = { 100, 2000, 150, 100, 100, 100 };

// Analyses every sequence with the bus at t_hz. True if every fixed sequence fits its budget. With t_a->report the
// depth, recursion and budget problems are added and the worst cases stored in the model.
static bool analyseAt( drv_build_t * t_b, analysis_t * t_a, uint32_t t_hz ) {

  static const char * const kRoots[] = { "/detect", "/init", "/poll/ops", "/write/ops", "/deinit", "/display/flush" };
  drv_model_t *             m        = t_b->m;
  bool                      fits     = true;
  bool                      report   = t_a->report;
  memset( t_a, 0, sizeof *t_a );
  t_a->hz     = t_hz;
  t_a->report = report;
  for ( uint16_t s = 0; s < DRV_SEQ_NAMED + m->namedCount; ++s ) {

    if ( !m->hasSeq[s] ) {

      continue;
    }
    analyseSeq( t_b, t_a, s );
    char root[48];
    snprintf( root, sizeof root, s < DRV_SEQ_NAMED ? "%s" : "/seq/%s", s < DRV_SEQ_NAMED ? kRoots[s] : drvSeqName( m, s ) );
    if ( report && t_a->depth[s] > kDrvMaxDepth ) {

      drvFail( t_b, root, 0, "ops nest deeper than %d levels (if, until, repeat and call each add one)", kDrvMaxDepth );
    }
    uint32_t ms = (uint32_t)( ( t_a->us[s] + 999 ) / 1000 );
    if ( s >= DRV_SEQ_NAMED || ms <= kBudgetMs[s] ) {

      continue;
    }
    fits = false;
    if ( report ) {

      if ( DRV_BUS_I2C == m->bus ) {

        drvFail( t_b, root, 0, "worst case %u ms exceeds the %u ms budget of %s at %u kHz", (unsigned)ms,
                 (unsigned)kBudgetMs[s], drvSeqName( m, s ), (unsigned)( t_hz / 1000 ) );
      }
      else {

        drvFail( t_b, root, 0, "worst case %u ms exceeds the %u ms budget of %s (receive timeouts count in full)",
                 (unsigned)ms, (unsigned)kBudgetMs[s], drvSeqName( m, s ) );
      }
    }
  }
  for ( uint16_t s = 0; report && s < DRV_SEQ_NAMED; ++s ) {

    m->worstMs[s] = (uint32_t)( ( t_a->us[s] + 999 ) / 1000 );
  }
  return fits;
}

void drvAnalyse( drv_build_t * t_b ) {

  static const uint32_t kSlower[] = { 1000000, 400000, 100000, kI2cBusMinHz };
  analysis_t *          a         = memCalloc( sizeof *a, MEM_BIG );
  drv_model_t *         m         = t_b->m;
  if ( !a ) {

    drvFail( t_b, "", 0, "out of memory" );
    return;
  }
  a->report   = true;
  m->minBusHz = m->speedHz;
  if ( analyseAt( t_b, a, DRV_BUS_I2C == m->bus ? m->speedHz : 0 ) && DRV_BUS_I2C == m->bus ) {

    a->report = false;  // how slow may a configuration run the bus before a budget breaks?
    for ( size_t k = 0; k < sizeof kSlower / sizeof kSlower[0]; ++k ) {

      if ( kSlower[k] >= m->speedHz ) {

        continue;
      }
      if ( !analyseAt( t_b, a, kSlower[k] ) ) {

        break;
      }
      m->minBusHz = kSlower[k];
    }
  }
  memFree( a );
}
