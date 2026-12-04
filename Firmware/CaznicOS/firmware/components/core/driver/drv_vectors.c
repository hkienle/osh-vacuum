// drv_vectors.c – Test vector runner: parameters and inputs from the vector, then detect / init / write / poll each
// against its transcript (a phase without a transcript is skipped), then the expected outputs.
#include "driver/drv_vectors.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "base/hexbytes.h"
#include "base/json.h"
#include "base/mem.h"
#include "driver/drv_bench.h"
#include "driver/drv_codevec.h"
#include "services/i2cbus.h"

typedef drv_script_t script_t;

// Transcript lines: I2C "w 00 4D", "w@0C 10", "r 66 66 93", "r@0C 01"; SPI "w …" (no D/C line), "c …" / "d …" (D/C low / high),
// "x …" (full duplex, followed by the "r" line clocked in), "r …"; UART "tx …", "rx …" (what the device sends).
typedef enum { LINE_W = 0, LINE_R, LINE_C, LINE_D, LINE_X, LINE_TX, LINE_RX } line_kind_t;

static const char * const kLineNames[] = { "w", "r", "c", "d", "x", "tx", "rx" };

enum { kScriptLineMax = 256 };  // a code block moves up to CZ_XFER_MAX bytes per direction

typedef struct {
  uint8_t kind;  // line_kind_t
  int     at;    // -1 = the node's address
  uint8_t bytes[kScriptLineMax];
  uint8_t mask[kScriptLineMax];
  size_t  n;
} line_t;

static bool isWrite( uint8_t t_kind ) { return LINE_R != t_kind && LINE_RX != t_kind; }

static void scriptFail( script_t * t_s, const char * t_what, const uint8_t * t_b, size_t t_n ) {

  char hex[3 * 16 + 1] = "";
  hexFormat( t_b, t_n < 16 ? t_n : 16, hex, sizeof hex );
  snprintf( t_s->msg, sizeof t_s->msg, "%s: line %d: %s%s%.48s%s", t_s->phase, t_s->line, t_what, t_n ? " " : "", hex,
            t_n > 16 ? " …" : "" );
  t_s->failed = true;
}

static bool parseLine( const char * t_s, line_t * t_out ) {

  unsigned     at = 0;
  const char * rest;
  t_out->at = -1;
  if ( 0 == strncmp( t_s, "tx", 2 ) || 0 == strncmp( t_s, "rx", 2 ) ) {

    t_out->kind = 't' == t_s[0] ? LINE_TX : LINE_RX;
    rest        = t_s + 2;
  }
  else {

    const char * k = strchr( "wrcdx", t_s[0] );
    if ( !t_s[0] || !k ) {

      return false;
    }
    t_out->kind = (uint8_t)( k - "wrcdx" );
    rest        = t_s + 1;
  }
  if ( ( LINE_W == t_out->kind || LINE_R == t_out->kind ) && '@' == *rest ) {

    if ( 1 != sscanf( rest + 1, "%x", &at ) ) return false;
    t_out->at = (int)at;
    rest += 1 + strspn( rest + 1, "0123456789abcdefABCDEFx" );
  }
  return ( !*rest || ' ' == *rest ) && hexParse( rest, t_out->bytes, isWrite( t_out->kind ) ? t_out->mask : NULL, kScriptLineMax, &t_out->n );
}

// Takes the next transcript line, which must be of kind t_kind (and, on I2C, of address t_addr).
static bool takeLine( script_t * t_s, uint8_t t_kind, int t_addr, line_t * t_out, const uint8_t * t_w, size_t t_wn ) {

  if ( !t_s->next ) {

    char what[64];
    snprintf( what, sizeof what, "transcript ended, driver %s", isWrite( t_kind ) ? "wrote" : "reads" );
    scriptFail( t_s, what, t_w, t_wn );
    return false;
  }
  if ( !cJSON_IsString( t_s->next ) || !parseLine( t_s->next->valuestring, t_out ) ) {

    scriptFail( t_s, "malformed transcript line", NULL, 0 );
    return false;
  }
  int addr = t_out->at < 0 ? t_s->mainAddr : t_out->at;
  if ( t_out->kind != t_kind || ( t_addr >= 0 && addr != t_addr ) ) {

    char what[96];
    if ( t_addr >= 0 ) {

      snprintf( what, sizeof what, "expected \"%.40s\", driver %s 0x%02X", t_s->next->valuestring,
                isWrite( t_kind ) ? "wrote to" : "reads from", t_addr );
    }
    else {

      snprintf( what, sizeof what, "expected \"%.40s\", driver: %s", t_s->next->valuestring, kLineNames[t_kind] );
    }
    scriptFail( t_s, what, t_w, t_wn );
    return false;
  }
  t_s->last = t_s->next;
  t_s->next = t_s->next->next;
  t_s->line++;
  return true;
}

static bool matches( const line_t * t_l, const uint8_t * t_w, size_t t_wn ) {

  if ( t_l->n != t_wn ) {

    return false;
  }
  for ( size_t k = 0; k < t_wn; ++k ) {

    if ( ( t_w[k] & t_l->mask[k] ) != ( t_l->bytes[k] & t_l->mask[k] ) ) {

      return false;
    }
  }
  return true;
}

// A write line of kind t_kind that must carry exactly t_w.
static bool takeWrite( script_t * t_s, uint8_t t_kind, int t_addr, const uint8_t * t_w, size_t t_wn ) {

  line_t l;
  char   what[96];
  if ( !takeLine( t_s, t_kind, t_addr, &l, t_w, t_wn ) ) {

    return false;
  }
  if ( !matches( &l, t_w, t_wn ) ) {

    t_s->line--;  // report the line that did not match
    snprintf( what, sizeof what, "expected \"%.40s\", driver %s", t_s->last->valuestring, t_addr >= 0 ? "wrote" : "sent" );
    scriptFail( t_s, what, t_w, t_wn );
    return false;
  }
  return true;
}

// A read line of exactly t_rn bytes into t_r.
static bool takeRead( script_t * t_s, int t_addr, uint8_t * t_r, size_t t_rn ) {

  line_t l;
  char   what[96];
  if ( !takeLine( t_s, LINE_R, t_addr, &l, NULL, 0 ) ) {

    return false;
  }
  if ( l.n != t_rn ) {

    t_s->line--;
    snprintf( what, sizeof what, "driver reads %u bytes, the transcript line has %u", (unsigned)t_rn, (unsigned)l.n );
    scriptFail( t_s, what, NULL, 0 );
    return false;
  }
  memcpy( t_r, l.bytes, t_rn );
  return true;
}

static err_t scriptXfer( drv_bus_t * t_bus, uint8_t t_addr, bool t_aux, const uint8_t * t_w, size_t t_wn, uint8_t * t_r,
                         size_t t_rn ) {

  script_t * s = t_bus->ctx;
  (void)t_aux;
  if ( ( t_wn || !t_rn ) && !takeWrite( s, LINE_W, t_addr, t_w, t_wn ) ) {

    return ERR_NACK;
  }
  return !t_rn || takeRead( s, t_addr, t_r, t_rn ) ? ERR_OK : ERR_NACK;
}

// UART receive: the "rx" line is what the device sends. Fewer bytes than the driver waits for (and no end byte) is
// a timeout, which the virtual clock passes in full; bytes beyond what the driver takes are a mismatch.
static err_t scriptRx( script_t * t_s, drv_bus_t * t_bus, drv_io_t * t_io ) {

  line_t l;
  char   what[96];
  size_t n = 0;
  if ( !takeLine( t_s, LINE_RX, -1, &l, NULL, 0 ) ) {

    return ERR_BUS;
  }
  while ( n < l.n && n < t_io->rn && !( t_io->until >= 0 && n && l.bytes[n - 1] == (uint8_t)t_io->until ) ) {

    t_io->r[n] = l.bytes[n];
    n++;
  }
  t_io->got = n;
  if ( n < l.n ) {

    t_s->line--;
    snprintf( what, sizeof what, "the driver takes %u bytes, the transcript line has %u", (unsigned)n, (unsigned)l.n );
    scriptFail( t_s, what, NULL, 0 );
    return ERR_BUS;
  }
  bool ended = t_io->until >= 0 && n && t_io->r[n - 1] == (uint8_t)t_io->until;
  if ( n < t_io->rn && !ended ) {

    t_bus->nowUs += t_io->timeoutUs;
    return ERR_TIMEOUT;
  }
  return ERR_OK;
}

static err_t scriptIo( drv_bus_t * t_bus, drv_io_t * t_io ) {

  script_t * s = t_bus->ctx;
  switch ( t_io->kind ) {

    case DRV_IO_TX: return takeWrite( s, LINE_TX, -1, t_io->w, t_io->wn ) ? ERR_OK : ERR_BUS;
    case DRV_IO_RX: return scriptRx( s, t_bus, t_io );
    case DRV_IO_RX_FLUSH: return ERR_OK;
    default: break;
  }
  uint8_t kind = t_io->duplex ? LINE_X : t_io->dc < 0 ? LINE_W : t_io->dc ? LINE_D : LINE_C;
  if ( t_io->wn && !takeWrite( s, kind, -1, t_io->w, t_io->wn ) ) {

    return ERR_BUS;
  }
  size_t rn = t_io->duplex ? t_io->wn : t_io->rn;
  return !rn || takeRead( s, -1, t_io->r, rn ) ? ERR_OK : ERR_BUS;
}

// cz_uart_available: the length of the next line if it is "rx", without taking it.
static size_t scriptAvailable( drv_bus_t * t_bus ) {

  script_t * s = t_bus->ctx;
  line_t     l;
  if ( !s->next || !cJSON_IsString( s->next ) || !parseLine( s->next->valuestring, &l ) ) {

    return 0;
  }
  return LINE_RX == l.kind ? l.n : 0;
}

void drvScriptBus( drv_script_t * t_s, drv_bus_t * t_bus, const cJSON * t_lines, const char * t_phase, uint8_t t_addr ) {

  *t_s   = ( drv_script_t ){ .next = t_lines ? t_lines->child : NULL, .line = 1, .phase = t_phase, .mainAddr = t_addr };
  *t_bus = ( drv_bus_t ){ .xfer = scriptXfer, .io = scriptIo, .available = scriptAvailable, .ctx = t_s, .virtualTime = true };
}

bool drvScriptEnd( const drv_script_t * t_s, err_t t_err, const char * t_why, char * t_msg, size_t t_size ) {

  if ( t_s->failed ) {

    snprintf( t_msg, t_size, "%s", t_s->msg );  // the transcript's reason wins: it says what the device saw
    return false;
  }
  if ( ERR_OK != t_err ) {

    snprintf( t_msg, t_size, "%s: %s", t_s->phase, t_why );
    return false;
  }
  if ( t_s->next ) {

    snprintf( t_msg, t_size, "%s: line %d \"%.40s\" was not used", t_s->phase, t_s->line,
              cJSON_IsString( t_s->next ) ? t_s->next->valuestring : "?" );
    return false;
  }
  return true;
}

// ---------------------------------------------------------------- vectors

// Runs one phase against its transcript (t_seq kDrvNone: an actuator's safe bytes); false with a message on any
// mismatch or error.
static bool runPhase( drv_bench_t * t_b, const cJSON * t_vec, const char * t_phase, uint16_t t_seq, char * t_msg, size_t t_size ) {

  const cJSON * lines = cJSON_GetObjectItemCaseSensitive( t_vec, t_phase );
  script_t      s;
  drv_bus_t     bus;
  node_err_t    err;
  char          why[sizeof err.msg + sizeof err.code + sizeof err.op + 8];
  if ( !lines ) {

    return true;
  }
  drvScriptBus( &s, &bus, lines, t_phase, t_b->inst.addr );
  err_t rc = kDrvNone == t_seq ? drvExecSafe( &t_b->inst, &bus, &err ) : drvExecRun( &t_b->inst, t_seq, &bus, &err );
  if ( ERR_OK != rc ) {

    snprintf( why, sizeof why, "%s (%s, %s)", err.msg, err.code, err.op );
  }
  return drvScriptEnd( &s, rc, why, t_msg, t_size );
}

// Compares one expected output; false with a message.
static bool expectOne( const drv_bench_t * t_b, const cJSON * t_exp, char * t_msg, size_t t_size ) {

  int k = -1;
  for ( uint8_t j = 0; j < t_b->m->outCount; ++j ) {

    k = 0 == strcmp( t_b->m->outputs[j].id, t_exp->string ) ? j : k;
  }
  if ( k < 0 ) {

    snprintf( t_msg, t_size, "expect: \"%.20s\" is not an output", t_exp->string );
    return false;
  }
  double        v     = t_b->inst.nums[t_b->m->outBase + k];
  const cJSON * want  = cJSON_IsArray( t_exp ) ? cJSON_GetArrayItem( t_exp, 0 ) : t_exp;
  const cJSON * tol   = cJSON_IsArray( t_exp ) ? cJSON_GetArrayItem( t_exp, 1 ) : NULL;
  bool          ok    = false;
  if ( cJSON_IsNull( t_exp ) ) ok = isnan( v );
  else if ( cJSON_IsBool( t_exp ) ) ok = !isnan( v ) && ( 0 != v ) == cJSON_IsTrue( t_exp );
  else if ( cJSON_IsNumber( want ) ) {

    double slack = ( cJSON_IsNumber( tol ) ? tol->valuedouble : 0 ) + 1e-9 * fmax( 1.0, fabs( want->valuedouble ) );
    ok           = !isnan( v ) && fabs( v - want->valuedouble ) <= slack;
  }
  if ( !ok ) {

    char want_text[48];
    char * j = cJSON_PrintUnformatted( t_exp );
    snprintf( want_text, sizeof want_text, "%s", j ? j : "?" );
    memFree( j );
    snprintf( t_msg, t_size, "%s is %.6g, expected %s", t_exp->string, v, want_text );
  }
  return ok;
}

static bool checkExpect( const drv_bench_t * t_b, const cJSON * t_vec, char * t_msg, size_t t_size ) {

  const cJSON * it;
  const cJSON * expect = cJSON_GetObjectItemCaseSensitive( t_vec, "expect" );
  if ( expect && !cJSON_IsObject( expect ) ) {

    snprintf( t_msg, t_size, "expect: must be an object of output id → value" );
    return false;
  }
  cJSON_ArrayForEach( it, expect ) {

    if ( !expectOne( t_b, it, t_msg, t_size ) ) {

      return false;
    }
  }
  return true;
}

static void runVector( const drv_model_t * t_m, const cJSON * t_vec, drv_vector_result_t * t_res ) {

  drv_bench_t b;
  char *      msg = t_res->msg;
  size_t      sz  = sizeof t_res->msg;
  snprintf( t_res->name, sizeof t_res->name, "%s", jsonStr( t_vec, "name", "(unnamed)" ) );
  t_res->pass = false;
  if ( !cJSON_IsObject( t_vec ) ) {

    snprintf( msg, sz, "a test vector must be an object" );
    return;
  }
  if ( !drvBenchOpen( &b, t_m ) ) {

    snprintf( msg, sz, "out of memory" );
  }
  else {

    drvInstReset( &b.inst );
    t_res->pass = drvBenchParams( &b, cJSON_GetObjectItemCaseSensitive( t_vec, "params" ), msg, sz ) &&
                  drvBenchInputs( &b, cJSON_GetObjectItemCaseSensitive( t_vec, "inputs" ), msg, sz ) &&
                  runPhase( &b, t_vec, "detect", DRV_SEQ_DETECT, msg, sz ) && runPhase( &b, t_vec, "init", DRV_SEQ_INIT, msg, sz ) &&
                  runPhase( &b, t_vec, "write", DRV_SEQ_WRITE, msg, sz ) &&
                  runPhase( &b, t_vec, "poll", DRV_SEQ_POLL, msg, sz ) && checkExpect( &b, t_vec, msg, sz ) &&
                  runPhase( &b, t_vec, "safe", kDrvNone, msg, sz );
  }
  if ( t_res->pass ) {

    msg[0] = 0;
  }
  drvBenchClose( &b );
}

int drvVectorsRun( const drv_model_t * t_m, drv_vector_result_t * t_out, int t_cap, int * t_count ) {

  int           failed = 0, n = 0;
  const cJSON * it;
  if ( t_m->isCode ) {

    return drvCodeVecRun( t_m, NULL, t_out, t_cap, t_count );
  }
  cJSON_ArrayForEach( it, t_m->tests ) {

    drv_vector_result_t res;
    runVector( t_m, it, &res );
    failed += !res.pass;
    if ( n < t_cap ) {

      t_out[n] = res;
    }
    n++;
  }
  *t_count = n;
  return failed;
}

int drvVectorsFirstFailure( const drv_model_t * t_m, drv_vector_result_t * t_out ) {

  int           k = 0;
  const cJSON * it;
  if ( t_m->isCode ) {

    return drvCodeVecFirstFailure( t_m, NULL, t_out );
  }
  cJSON_ArrayForEach( it, t_m->tests ) {

    runVector( t_m, it, t_out );
    if ( !t_out->pass ) {

      return k;
    }
    k++;
  }
  return -1;
}
