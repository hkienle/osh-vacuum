// drv_vectors.c – Test vector runner: parameters and inputs from the vector, then init / write / poll each against
// its transcript (a phase without a transcript is skipped), then the expected outputs.
#include "driver/drv_vectors.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "base/hexbytes.h"
#include "base/json.h"
#include "base/mem.h"
#include "driver/drv_display.h"
#include "driver/drv_exec.h"
#include "graph/descriptor.h"
#include "graph/params.h"
#include "services/i2cbus.h"

typedef struct {
  const cJSON * last;      // line taken last
  const cJSON * next;      // next transcript line
  int           line;      // 1-based number of the next line
  const char *  phase;
  uint8_t       mainAddr;
  bool          failed;
  char          msg[128];
} script_t;

typedef struct {
  bool    write;
  int     at;  // -1 = the node's address
  uint8_t bytes[kI2cXferMax];
  uint8_t mask[kI2cXferMax];
  size_t  n;
} line_t;

static void scriptFail( script_t * t_s, const char * t_what, const uint8_t * t_b, size_t t_n ) {

  char hex[3 * kI2cXferMax + 1] = "";
  hexFormat( t_b, t_n, hex, sizeof hex );
  snprintf( t_s->msg, sizeof t_s->msg, "%s: line %d: %s%s%.48s", t_s->phase, t_s->line, t_what, t_n ? " " : "", hex );
  t_s->failed = true;
}

// Parses "w 00 4D", "w@0C 10", "r 66 66 93". False if malformed.
static bool parseLine( const char * t_s, line_t * t_out ) {

  unsigned at = 0;
  t_out->write = 'w' == t_s[0];
  t_out->at    = -1;
  if ( ( 'w' != t_s[0] && 'r' != t_s[0] ) ) {

    return false;
  }
  const char * rest = t_s + 1;
  if ( '@' == *rest ) {

    if ( 1 != sscanf( rest + 1, "%x", &at ) ) return false;
    t_out->at = (int)at;
    rest += 1 + strspn( rest + 1, "0123456789abcdefABCDEFx" );
  }
  return hexParse( rest, t_out->bytes, t_out->write ? t_out->mask : NULL, kI2cXferMax, &t_out->n );
}

// Takes the next transcript line, which must be of the given direction and address.
static bool takeLine( script_t * t_s, bool t_write, uint8_t t_addr, line_t * t_out, const uint8_t * t_w, size_t t_wn ) {

  if ( !t_s->next ) {

    scriptFail( t_s, t_write ? "transcript ended, driver wrote" : "transcript ended, driver reads", t_w, t_wn );
    return false;
  }
  if ( !cJSON_IsString( t_s->next ) || !parseLine( t_s->next->valuestring, t_out ) ) {

    scriptFail( t_s, "malformed transcript line", NULL, 0 );
    return false;
  }
  int addr = t_out->at < 0 ? t_s->mainAddr : t_out->at;
  if ( t_out->write != t_write || addr != t_addr ) {

    char what[80];
    snprintf( what, sizeof what, "expected \"%.40s\", driver %s 0x%02X", t_s->next->valuestring,
              t_write ? "wrote to" : "reads from", t_addr );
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

static err_t scriptXfer( drv_bus_t * t_bus, uint8_t t_addr, bool t_aux, const uint8_t * t_w, size_t t_wn, uint8_t * t_r,
                         size_t t_rn ) {

  script_t * s = t_bus->ctx;
  line_t     l;
  char       what[96];
  (void)t_aux;
  if ( t_wn || !t_rn ) {

    if ( !takeLine( s, true, t_addr, &l, t_w, t_wn ) ) return ERR_NACK;
    if ( !matches( &l, t_w, t_wn ) ) {

      s->line--;  // report the line that did not match
      snprintf( what, sizeof what, "expected \"%.40s\", driver wrote", s->last->valuestring );
      scriptFail( s, what, t_w, t_wn );
      return ERR_NACK;
    }
  }
  if ( t_rn ) {

    if ( !takeLine( s, false, t_addr, &l, NULL, 0 ) ) return ERR_NACK;
    if ( l.n != t_rn ) {

      s->line--;
      snprintf( what, sizeof what, "driver reads %u bytes, the transcript line has %u", (unsigned)t_rn, (unsigned)l.n );
      scriptFail( s, what, NULL, 0 );
      return ERR_NACK;
    }
    memcpy( t_r, l.bytes, t_rn );
  }
  return ERR_OK;
}

// ---------------------------------------------------------------- vectors

typedef struct {
  const drv_model_t * m;
  drv_inst_t          inst;
  node_desc_t         desc;
  bool                haveDesc;
  param_set_t *       params;
} bench_t;

static bool benchOpen( bench_t * t_b, const drv_model_t * t_m ) {

  memset( t_b, 0, sizeof *t_b );
  t_b->m          = t_m;
  t_b->inst.m     = t_m;
  t_b->inst.addr  = t_m->addrs[0];
  t_b->inst.nums  = memCalloc( ( t_m->slotCount + 1u ) * sizeof( double ), MEM_BIG );
  t_b->inst.bufs  = memCalloc( t_m->bufBytes + 1u, MEM_BIG );
  t_b->inst.bufLens = memCalloc( ( t_m->bufCount + 1u ) * sizeof( uint16_t ), MEM_BIG );
  t_b->inst.fb    = t_m->isDisplay ? memCalloc( drvDisplayBytes( t_m ), MEM_BIG ) : NULL;
  t_b->params     = memCalloc( sizeof *t_b->params, MEM_BIG );
  t_b->haveDesc   = descriptorParse( t_m->descriptor, &t_b->desc, NULL );
  return t_b->inst.nums && t_b->inst.bufs && t_b->inst.bufLens && t_b->params && t_b->haveDesc &&
         ( !t_m->isDisplay || t_b->inst.fb );
}

static void benchClose( bench_t * t_b ) {

  memFree( t_b->inst.nums );
  memFree( t_b->inst.bufs );
  memFree( t_b->inst.bufLens );
  memFree( t_b->inst.fb );
  memFree( t_b->params );
  if ( t_b->haveDesc ) {

    descriptorFree( &t_b->desc );
  }
}

// Parameter defaults, then the vector's values, into the number slots. False with a message on a bad value.
static bool applyParams( bench_t * t_b, const cJSON * t_values, char * t_msg, size_t t_size ) {

  const cJSON * it;
  cJSON_ArrayForEach( it, t_values ) {

    int k = paramIndex( &t_b->desc, it->string );
    if ( k < 0 || k >= t_b->m->paramCount ) {

      snprintf( t_msg, t_size, "params: \"%.20s\" is not a parameter of this driver", it->string );
      return false;
    }
  }
  paramSetInit( t_b->params, &t_b->desc );
  for ( uint8_t k = 0; k < t_b->m->paramCount; ++k ) {

    const param_desc_t * d = &t_b->desc.params[k];
    char                 why[64];
    if ( !paramFromConfig( d, t_values, &t_b->params->v[k], why, sizeof why ) ) {

      snprintf( t_msg, t_size, "params: %s %s", d->id, why );
      return false;
    }
    t_b->inst.nums[k] = t_b->params->v[k].num;
  }
  return true;
}

static bool applyInputs( bench_t * t_b, const cJSON * t_values, char * t_msg, size_t t_size ) {

  const cJSON * it;
  cJSON_ArrayForEach( it, t_values ) {

    int k = -1;
    for ( uint8_t j = 0; j < t_b->m->inCount; ++j ) {

      k = 0 == strcmp( t_b->m->inputs[j].id, it->string ) ? j : k;
    }
    uint32_t rgb = 0;
    double * slot = k >= 0 ? &t_b->inst.nums[t_b->m->inBase + k] : NULL;
    if ( slot && cJSON_IsNumber( it ) ) *slot = it->valuedouble;
    else if ( slot && cJSON_IsBool( it ) ) *slot = cJSON_IsTrue( it );
    else if ( slot && cJSON_IsString( it ) && valueColorParse( it->valuestring, &rgb ) ) *slot = rgb;
    else {

      snprintf( t_msg, t_size, "inputs: \"%.20s\" is not an input of this driver or has a wrong value", it->string );
      return false;
    }
  }
  return true;
}

// Runs one phase against its transcript; false with a message on any mismatch or error.
static bool runPhase( bench_t * t_b, const cJSON * t_vec, const char * t_phase, uint16_t t_seq, char * t_msg, size_t t_size ) {

  const cJSON * lines = cJSON_GetObjectItemCaseSensitive( t_vec, t_phase );
  script_t      s     = { .next = lines ? lines->child : NULL, .line = 1, .phase = t_phase, .mainAddr = t_b->inst.addr };
  drv_bus_t     bus   = { .xfer = scriptXfer, .ctx = &s, .virtualTime = true };
  node_err_t    err;
  if ( !lines ) {

    return true;
  }
  err_t rc = drvExecRun( &t_b->inst, t_seq, &bus, &err );
  if ( !s.failed && ERR_OK != rc ) {

    snprintf( t_msg, t_size, "%s: %s (%s, %s)", t_phase, err.msg, err.code, err.op );
    return false;
  }
  if ( !s.failed && s.next ) {

    snprintf( t_msg, t_size, "%s: line %d \"%.40s\" was not used", t_phase, s.line, cJSON_IsString( s.next ) ? s.next->valuestring : "?" );
    return false;
  }
  if ( s.failed ) {

    snprintf( t_msg, t_size, "%s", s.msg );
  }
  return !s.failed;
}

// Compares one expected output; false with a message.
static bool expectOne( const bench_t * t_b, const cJSON * t_exp, char * t_msg, size_t t_size ) {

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

static bool checkExpect( const bench_t * t_b, const cJSON * t_vec, char * t_msg, size_t t_size ) {

  const cJSON * it;
  cJSON_ArrayForEach( it, cJSON_GetObjectItemCaseSensitive( t_vec, "expect" ) ) {

    if ( !expectOne( t_b, it, t_msg, t_size ) ) {

      return false;
    }
  }
  return true;
}

static void runVector( const drv_model_t * t_m, const cJSON * t_vec, drv_vector_result_t * t_res ) {

  bench_t b;
  char *  msg = t_res->msg;
  size_t  sz  = sizeof t_res->msg;
  snprintf( t_res->name, sizeof t_res->name, "%s", jsonStr( t_vec, "name", "(unnamed)" ) );
  t_res->pass = false;
  if ( !benchOpen( &b, t_m ) ) {

    snprintf( msg, sz, "out of memory" );
  }
  else {

    drvInstReset( &b.inst );
    t_res->pass = applyParams( &b, cJSON_GetObjectItemCaseSensitive( t_vec, "params" ), msg, sz ) &&
                  applyInputs( &b, cJSON_GetObjectItemCaseSensitive( t_vec, "inputs" ), msg, sz ) &&
                  runPhase( &b, t_vec, "init", DRV_SEQ_INIT, msg, sz ) && runPhase( &b, t_vec, "write", DRV_SEQ_WRITE, msg, sz ) &&
                  runPhase( &b, t_vec, "poll", DRV_SEQ_POLL, msg, sz ) && checkExpect( &b, t_vec, msg, sz );
  }
  if ( t_res->pass ) {

    msg[0] = 0;
  }
  benchClose( &b );
}

int drvVectorsRun( const drv_model_t * t_m, drv_vector_result_t * t_out, int t_cap, int * t_count ) {

  int           failed = 0, n = 0;
  const cJSON * it;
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
