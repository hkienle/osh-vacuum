// drv_load.c – Loader entry point: top-level keys, addresses, parameters, ports, vars and profiles of a driver file
// (PLAN §5.3). Ops are compiled by drv_compile, the descriptor is built by drv_desc.
#include "driver/drv_load.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/json.h"
#include "base/mem.h"
#include "caznic/limits.h"
#include "driver/drv_build.h"
#include "driver/drv_display.h"
#include "graph/node.h"
#include "graph/params.h"
#include "services/i2cbus.h"

static const char * const kKinds[]     = { "sensor", "input", "display", "light", "io" };
// Instance parameters, and those the loader adds to display drivers (drv_display.h).
static const char * const kReserved[]  = { "addr",    "mux_ch",  "text_size", "decimals", "screen1", "screen2",
                                           "screen3", "screen4", "labels1",   "labels2",  "labels3", "labels4",
                                           "icon1",   "icon2",   "icon3",     "icon4" };
static const char * const kFixedSeqs[] = { "detect", "init", "poll", "write", "deinit", "flush" };

// ---------------------------------------------------------------- shared helpers (drv_build.h)

void drvFail( drv_build_t * t_b, const char * t_path, int t_col, const char * t_fmt, ... ) {

  va_list ap;
  va_start( ap, t_fmt );
  problem_t * p = problemsAddV( t_b->p, SEV_ERROR, "driver", t_fmt, ap );
  va_end( ap );
  problemSetPath( p, t_path, t_col );
  t_b->errors++;
}

uint16_t drvAddString( drv_build_t * t_b, const char * t_s ) {

  size_t n = strlen( t_s ) + 1;
  if ( t_b->strLen + n > 0xFFFF ) {

    drvFail( t_b, "", 0, "more than 64 kB of names, paths and messages" );
    return 0;
  }
  if ( t_b->strLen + n > t_b->strCap ) {

    uint32_t cap  = ( t_b->strLen + (uint32_t)n ) * 2 + 64;
    char *   next = memAlloc( cap, MEM_BIG );
    if ( !next ) {

      drvFail( t_b, "", 0, "out of memory" );
      return 0;
    }
    memcpy( next, t_b->m->strings, t_b->strLen );
    memFree( t_b->m->strings );
    t_b->m->strings = next;
    t_b->strCap     = cap;
  }
  memcpy( t_b->m->strings + t_b->strLen, t_s, n );
  t_b->strLen += (uint32_t)n;
  return (uint16_t)( t_b->strLen - n );
}

bool drvParseAddr( const cJSON * t_v, uint8_t * t_out ) {

  unsigned     a = 0;
  const char * s = cJSON_IsString( t_v ) ? t_v->valuestring : "";
  if ( '0' != s[0] || ( 'x' != s[1] && 'X' != s[1] ) || !paramAddrParse( t_v, &a ) || a < 0x03 || a > 0x77 ) {

    return false;
  }
  *t_out = (uint8_t)a;
  return true;
}

bool drvMembers( drv_build_t * t_b, const cJSON * t_v, const char * t_path, const char * t_what ) {

  if ( t_v && !cJSON_IsObject( t_v ) ) {

    drvFail( t_b, t_path, 0, "must be an object of %s", t_what );
    return false;
  }
  return true;
}

// Checks a string member: required or not, 1 to t_max UTF-8 characters.
static const char * needString( drv_build_t * t_b, const cJSON * t_o, const char * t_key, const char * t_path,
                                size_t t_max, bool t_required ) {

  const cJSON * v = jsonGet( t_o, t_key );
  if ( !v ) {

    if ( t_required ) {

      drvFail( t_b, t_path, 0, "\"%s\" is required", t_key );
    }
    return NULL;
  }
  size_t chars = 0;
  for ( const char * c = cJSON_IsString( v ) ? v->valuestring : ""; *c; ++c ) {

    chars += ( (unsigned char)*c & 0xC0 ) != 0x80;
  }
  if ( !cJSON_IsString( v ) || 0 == chars || chars > t_max ) {

    drvFail( t_b, t_path, 0, "\"%s\" must be text of 1 to %u characters", t_key, (unsigned)t_max );
    return NULL;
  }
  return v->valuestring;
}

static bool oneOf( const char * t_s, const char * const * t_list, size_t t_n ) {

  for ( size_t k = 0; t_s && k < t_n; ++k ) {

    if ( 0 == strcmp( t_s, t_list[k] ) ) {

      return true;
    }
  }
  return false;
}

// ---------------------------------------------------------------- versions

// One numeric part of a version: digits without a leading zero (except "0" itself). Returns the end or NULL.
static const char * versionPart( const char * t_s ) {

  size_t n = strspn( t_s, "0123456789" );
  return ( 0 == n || n > 9 || ( '0' == t_s[0] && n > 1 ) ) ? NULL : t_s + n;
}

bool drvVersionValid( const char * t_v ) {

  const char * p = t_v ? versionPart( t_v ) : NULL;
  for ( int k = 0; k < 2 && p; ++k ) {

    p = '.' == *p ? versionPart( p + 1 ) : NULL;
  }
  if ( !p || 0 == *p ) {

    return NULL != p;
  }
  return '-' == p[0] && p[1] && strspn( p + 1, "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ.-" ) == strlen( p + 1 );
}

int drvVersionCompare( const char * t_a, const char * t_b ) {

  bool va = drvVersionValid( t_a ), vb = drvVersionValid( t_b );
  if ( !va || !vb ) {

    return (int)va - (int)vb;
  }
  unsigned a[3], b[3];
  sscanf( t_a, "%u.%u.%u", &a[0], &a[1], &a[2] );
  sscanf( t_b, "%u.%u.%u", &b[0], &b[1], &b[2] );
  for ( int k = 0; k < 3; ++k ) {

    if ( a[k] != b[k] ) {

      return a[k] < b[k] ? -1 : 1;
    }
  }
  const char * pa = strchr( t_a, '-' );
  const char * pb = strchr( t_b, '-' );
  if ( !pa || !pb ) {

    return pa ? -1 : pb ? 1 : 0;  // a pre-release sorts before the release
  }
  return strcmp( pa, pb );
}

const char * drvSeqName( const drv_model_t * t_m, uint16_t t_seq ) {

  if ( t_seq < DRV_SEQ_NAMED ) {

    return kFixedSeqs[t_seq];
  }
  return t_seq - DRV_SEQ_NAMED < t_m->namedCount ? drvStr( t_m, t_m->namedNames[t_seq - DRV_SEQ_NAMED] ) : "?";
}

// ---------------------------------------------------------------- header and bus

static void checkHeader( drv_build_t * t_b ) {

  const cJSON * r  = t_b->root;
  drv_model_t * m  = t_b->m;
  const cJSON * fv = jsonGet( r, "driver" );
  if ( !cJSON_IsNumber( fv ) || 1 != fv->valueint ) {

    drvFail( t_b, "/driver", 0, "\"driver\" must be 1 (the format version)" );
  }
  if ( jsonNum( r, "requires", 1 ) > kDrvCaps ) {

    drvFail( t_b, "/requires", 0, "needs interpreter level %g, this firmware has %d", jsonNum( r, "requires", 1 ), kDrvCaps );
  }
  const char * id = needString( t_b, r, "id", "/id", kDrvIdMax, true );
  if ( id && ( !islower( (unsigned char)id[0] ) || strlen( id ) < 2 || strspn( id, "abcdefghijklmnopqrstuvwxyz0123456789_" ) != strlen( id ) ) ) {

    drvFail( t_b, "/id", 0, "id must match [a-z][a-z0-9_]{1,23}" );
  }
  const char * version = needString( t_b, r, "version", "/version", sizeof m->version - 1, true );
  if ( version && !drvVersionValid( version ) ) {

    drvFail( t_b, "/version", 0, "version must be a semantic version like 1.0.0" );
  }
  const char * name = needString( t_b, r, "name", "/name", 24, true );
  needString( t_b, r, "summary", "/summary", 60, true );
  const char * kind = needString( t_b, r, "category", "/category", 12, true );
  if ( kind && !oneOf( kind, kKinds, sizeof kKinds / sizeof kKinds[0] ) ) {

    drvFail( t_b, "/category", 0, "category must be sensor, input, display, light or io" );
  }
  strCopy( m->id, sizeof m->id, id ? id : "" );
  strCopy( m->version, sizeof m->version, version ? version : "" );
  strCopy( m->name, sizeof m->name, name ? name : "" );
  strCopy( m->kind, sizeof m->kind, kind ? kind : "" );
}

// Reads an address list ("addr" or "aux") into t_out; reports reserved and malformed entries.
static uint8_t readAddrs( drv_build_t * t_b, const cJSON * t_arr, const char * t_key, uint8_t * t_out, uint8_t t_max ) {

  uint8_t       n = 0;
  const cJSON * it;
  cJSON_ArrayForEach( it, t_arr ) {

    char path[32];
    snprintf( path, sizeof path, "/i2c/%s/%u", t_key, n );
    uint8_t a = 0;
    if ( n >= t_max || !cJSON_IsString( it ) || !drvParseAddr( it, &a ) ) {

      drvFail( t_b, path, 0, n >= t_max ? "at most %u addresses" : "an address is a string like \"0x44\"", t_max );
    }
    else if ( kI2cInaAddr == a ) {

      drvFail( t_b, path, 0, "0x45 belongs to the on-board current sensor" );
    }
    t_out[n < t_max ? n : t_max - 1] = a;
    n += n < t_max;
  }
  return n;
}

static void checkI2c( drv_build_t * t_b ) {

  const cJSON * i2c  = jsonGet( t_b->root, "i2c" );
  const cJSON * addr = jsonGet( i2c, "addr" );
  if ( !cJSON_IsObject( i2c ) || !cJSON_IsArray( addr ) || 0 == cJSON_GetArraySize( addr ) ) {

    drvFail( t_b, "/i2c", 0, "\"i2c\" needs \"addr\": a list of at least one address" );
    return;
  }
  t_b->m->addrCount = readAddrs( t_b, addr, "addr", t_b->m->addrs, kDrvMaxAddrs );
  if ( jsonGet( i2c, "aux" ) ) {

    t_b->m->auxCount = readAddrs( t_b, jsonGet( i2c, "aux" ), "aux", t_b->m->aux, kDrvMaxAux );
  }
  double speed = jsonNum( i2c, "speed", 400000 );
  double ma    = jsonNum( i2c, "current_ma", 0 );
  if ( speed < kI2cDevMinHz || speed > kI2cBusMaxHz ) {

    drvFail( t_b, "/i2c/speed", 0, "speed must be between %d and %d Hz", kI2cDevMinHz, kI2cBusMaxHz );
  }
  if ( ma < 0 || ma > 250 ) {

    drvFail( t_b, "/i2c/current_ma", 0, "current_ma must be between 0 and 250" );
  }
  t_b->m->speedHz = speed >= kI2cDevMinHz && speed <= kI2cBusMaxHz ? (uint32_t)speed : 400000u;
}

// ---------------------------------------------------------------- names

// True if t_name is already a parameter, port or var of the driver.
static bool nameTaken( const drv_build_t * t_b, const char * t_name ) {

  const drv_model_t * m = t_b->m;
  for ( uint8_t k = 0; k < m->paramCount; ++k ) {

    if ( 0 == strcmp( t_b->params[k], t_name ) ) return true;
  }
  for ( uint8_t k = 0; k < m->inCount; ++k ) {

    if ( 0 == strcmp( m->inputs[k].id, t_name ) ) return true;
  }
  for ( uint8_t k = 0; k < m->outCount; ++k ) {

    if ( 0 == strcmp( m->outputs[k].id, t_name ) ) return true;
  }
  for ( uint8_t k = 0; k < m->varCount; ++k ) {

    if ( 0 == strcmp( t_b->vars[k], t_name ) ) return true;
  }
  return false;
}

// Checks an identifier for a new parameter, port or var.
static bool newName( drv_build_t * t_b, const char * t_name, const char * t_path ) {

  if ( !t_name || !nodeIdValid( t_name ) ) {

    drvFail( t_b, t_path, 0, "a name must match [a-z][a-z0-9_]{0,15}" );
    return false;
  }
  if ( nameTaken( t_b, t_name ) || oneOf( t_name, kReserved, sizeof kReserved / sizeof kReserved[0] ) ) {

    drvFail( t_b, t_path, 0, "\"%s\" is used twice or reserved", t_name );
    return false;
  }
  return true;
}

// ---------------------------------------------------------------- parameters, ports, vars

static void readParams( drv_build_t * t_b ) {

  static const char * const kTypes[] = { "num", "bool", "enum", "color" };
  const cJSON *             it;
  int                       k = 0;
  cJSON_ArrayForEach( it, jsonGet( t_b->root, "params" ) ) {

    char path[32];
    snprintf( path, sizeof path, "/params/%d", k++ );
    if ( t_b->m->paramCount >= kDrvMaxParams ) {

      drvFail( t_b, path, 0, "at most %d parameters", kDrvMaxParams );
      return;
    }
    const char * id = jsonStr( it, "id", NULL );
    if ( !newName( t_b, id, path ) ) {

      continue;
    }
    if ( !oneOf( jsonStr( it, "type", "" ), kTypes, sizeof kTypes / sizeof kTypes[0] ) ) {

      drvFail( t_b, path, 0, "driver parameters are num, bool, enum or color" );
    }
    strCopy( t_b->params[t_b->m->paramCount], kDrvNameMax + 1, id );
    t_b->m->paramLive[t_b->m->paramCount++] = jsonBool( it, "live", false );
  }
}

// Value of a port default or safe value as a number slot value; false if it does not fit the type.
static bool portNumber( const cJSON * t_v, uint8_t t_type, double * t_out ) {

  uint32_t rgb = 0;
  switch ( t_type ) {

    case VAL_NUM: *t_out = cJSON_IsNumber( t_v ) ? t_v->valuedouble : NAN; return cJSON_IsNumber( t_v );
    case VAL_BOOL: *t_out = cJSON_IsTrue( t_v ); return cJSON_IsBool( t_v );
    default:
      if ( !cJSON_IsString( t_v ) || !valueColorParse( t_v->valuestring, &rgb ) ) return false;
      *t_out = rgb;
      return true;
  }
}

static void readPort( drv_build_t * t_b, const cJSON * t_port, bool t_input, const char * t_path ) {

  drv_model_t * m   = t_b->m;
  uint8_t *     cnt = t_input ? &m->inCount : &m->outCount;
  drv_port_t *  p   = t_input ? &m->inputs[*cnt] : &m->outputs[*cnt];
  const char *  id  = jsonStr( t_port, "id", NULL );
  val_type_t    type;
  if ( m->inCount + m->outCount >= kDrvMaxPorts ) {

    drvFail( t_b, t_path, 0, "at most %d ports", kDrvMaxPorts );
    return;
  }
  if ( !newName( t_b, id, t_path ) ) {

    return;
  }
  if ( !valueTypeParse( jsonStr( t_port, "type", "" ), &type ) || VAL_TEXT == type ) {

    drvFail( t_b, t_path, 0, "driver ports are num, bool or color" );
    type = VAL_NUM;
  }
  strCopy( p->id, sizeof p->id, id );
  p->type = (uint8_t)type;
  p->def  = VAL_NUM == type ? NAN : 0;
  if ( t_input && jsonGet( t_port, "default" ) && !portNumber( jsonGet( t_port, "default" ), p->type, &p->def ) ) {

    drvFail( t_b, t_path, 0, "the default does not fit the port type" );
  }
  ( *cnt )++;
}

static void readPorts( drv_build_t * t_b ) {

  static const char * const kKeys[] = { "inputs", "outputs" };
  for ( int dir = 0; dir < 2; ++dir ) {

    int           k = 0;
    const cJSON * it;
    cJSON_ArrayForEach( it, jsonGet( t_b->root, kKeys[dir] ) ) {

      char path[32];
      snprintf( path, sizeof path, "/%s/%d", kKeys[dir], k++ );
      readPort( t_b, it, 0 == dir, path );
    }
  }
}

static void readSafe( drv_build_t * t_b ) {

  const cJSON * it;
  const cJSON * safe = jsonGet( t_b->root, "safe" );
  if ( !drvMembers( t_b, safe, "/safe", "input id → value" ) ) {

    return;
  }
  cJSON_ArrayForEach( it, safe ) {

    char path[48];
    snprintf( path, sizeof path, "/safe/%.16s", it->string );
    int k = -1;
    for ( uint8_t j = 0; j < t_b->m->inCount; ++j ) {

      k = 0 == strcmp( t_b->m->inputs[j].id, it->string ) ? j : k;
    }
    drv_port_t * p = k >= 0 ? &t_b->m->inputs[k] : NULL;
    if ( !p || !portNumber( it, p->type, &p->safe ) ) {

      drvFail( t_b, path, 0, p ? "the safe value does not fit the port type" : "\"%s\" is not an input", it->string );
      continue;
    }
    p->hasSafe = true;
  }
}

static void readVars( drv_build_t * t_b ) {

  const cJSON * it;
  const cJSON * vars = jsonGet( t_b->root, "vars" );
  if ( !drvMembers( t_b, vars, "/vars", "name → initial number" ) ) {

    return;
  }
  cJSON_ArrayForEach( it, vars ) {

    char path[48];
    snprintf( path, sizeof path, "/vars/%.16s", it->string );
    if ( t_b->m->varCount >= kDrvMaxVars || !cJSON_IsNumber( it ) ) {

      drvFail( t_b, path, 0, t_b->m->varCount >= kDrvMaxVars ? "at most %d vars" : "a var needs a number as initial value", kDrvMaxVars );
      continue;
    }
    if ( newName( t_b, it->string, path ) ) {

      strCopy( t_b->vars[t_b->m->varCount], kDrvNameMax + 1, it->string );
      t_b->m->varInit[t_b->m->varCount++] = it->valuedouble;
    }
  }
}

// ---------------------------------------------------------------- display profile and timing

// The display inputs (drv_display.h): four text slots and a bar per screen, then show (default 1) and on (default
// true). A parameter of the driver must not take one of their names.
static void displayInputs( drv_build_t * t_b ) {

  drv_model_t * m = t_b->m;
  for ( uint8_t k = 0; k < kDrvDispShow; ++k ) {

    drv_port_t * p = &m->inputs[k];
    drvDisplayPortId( k / kDrvDispSlots, k % kDrvDispSlots, p->id, sizeof p->id );
    p->type = k % kDrvDispSlots < kScrSlots ? VAL_TEXT : VAL_NUM;
    p->def  = VAL_TEXT == p->type ? 0 : NAN;
  }
  strCopy( m->inputs[kDrvDispShow].id, sizeof m->inputs[0].id, "show" );
  m->inputs[kDrvDispShow].type = VAL_NUM;
  m->inputs[kDrvDispShow].def  = 1;
  strCopy( m->inputs[kDrvDispOn].id, sizeof m->inputs[0].id, "on" );
  m->inputs[kDrvDispOn].type = VAL_BOOL;
  m->inputs[kDrvDispOn].def  = 1;
  m->inCount                 = kDrvDispInputs;
  for ( uint8_t k = 0; k < m->paramCount; ++k ) {

    for ( uint8_t j = 0; j < m->inCount; ++j ) {

      if ( 0 == strcmp( t_b->params[k], m->inputs[j].id ) ) {

        drvFail( t_b, "/params", 0, "\"%s\" is an input of every display", m->inputs[j].id );
      }
    }
  }
  if ( m->paramCount > kDrvDispOwnMax ) {

    drvFail( t_b, "/params", 0, "a display driver has at most %d parameters (the screens take the others)", kDrvDispOwnMax );
  }
}

static void readDisplay( drv_build_t * t_b ) {

  const cJSON * d = jsonGet( t_b->root, "display" );
  drv_model_t * m = t_b->m;
  if ( !d ) {

    return;
  }
  if ( jsonGet( t_b->root, "inputs" ) ) {

    drvFail( t_b, "/inputs", 0, "a display driver gets the standard display inputs; do not declare inputs" );
  }
  double w = jsonNum( d, "width", 0 ), h = jsonNum( d, "height", 0 ), fps = jsonNum( d, "max_fps", 10 );
  if ( w < 8 || w > 256 || h < 8 || h > 128 || fmod( h, 8 ) != 0 || fmod( w, 1 ) != 0 ) {

    drvFail( t_b, "/display", 0, "width 8–256 and height 8–128 (a multiple of 8) are required" );
  }
  if ( 0 != strcmp( jsonStr( d, "layout", "pages" ), "pages" ) || fps < 1 || fps > 30 ) {

    drvFail( t_b, "/display", 0, "layout must be \"pages\" and max_fps 1–30" );
  }
  if ( !cJSON_IsArray( jsonGet( d, "flush" ) ) ) {

    drvFail( t_b, "/display/flush", 0, "a display needs a \"flush\" sequence" );
  }
  bool sizeOk        = w >= 8 && w <= 256 && h >= 8 && h <= 128;  // only valid values are converted
  m->isDisplay       = true;
  m->display.width   = sizeOk ? (uint16_t)w : 8;
  m->display.height  = sizeOk ? (uint16_t)( (unsigned)h / 8u * 8u ) : 8;
  m->display.maxFps  = fps >= 1 && fps <= 30 ? (uint8_t)fps : 10;
  displayInputs( t_b );
}

static void readTiming( drv_build_t * t_b ) {

  const cJSON * poll  = jsonGet( t_b->root, "poll" );
  const cJSON * write = jsonGet( t_b->root, "write" );
  if ( poll ) {

    double every = jsonNum( poll, "every_ms", 0 );
    if ( every < kDrvMinPollMs || every > 60000 ) {

      drvFail( t_b, "/poll/every_ms", 0, "every_ms must be between %d and 60000", kDrvMinPollMs );
    }
    t_b->m->pollEveryMs = every > 0 && every <= 60000 ? (uint32_t)every : kDrvMinPollMs;
  }
  if ( write ) {

    double minMs = jsonNum( write, "min_ms", 0 );
    if ( minMs < 0 || minMs > 60000 ) {

      drvFail( t_b, "/write/min_ms", 0, "min_ms must be between 0 and 60000" );
    }
    t_b->m->writeMinMs = minMs > 0 && minMs <= 60000 ? (uint32_t)minMs : 0;
  }
  if ( !cJSON_IsArray( jsonGet( t_b->root, "init" ) ) ) {

    drvFail( t_b, "/init", 0, "\"init\" is required (an op list, may be empty)" );
  }
}

static void readNamedSeqs( drv_build_t * t_b ) {

  const cJSON * it;
  const cJSON * seq = jsonGet( t_b->root, "seq" );
  if ( !drvMembers( t_b, seq, "/seq", "name → op list" ) ) {

    return;
  }
  cJSON_ArrayForEach( it, seq ) {

    char path[48];
    snprintf( path, sizeof path, "/seq/%.16s", it->string );
    if ( t_b->m->namedCount >= kDrvMaxNamed || !nodeIdValid( it->string ) || !cJSON_IsArray( it ) ) {

      drvFail( t_b, path, 0, "at most %d named sequences, each a name like \"pixels\" and an op list", kDrvMaxNamed );
      continue;
    }
    t_b->m->namedNames[t_b->m->namedCount] = drvAddString( t_b, it->string );
    strCopy( t_b->named[t_b->m->namedCount++], kDrvNameMax + 1, it->string );
  }
}

// ---------------------------------------------------------------- entry point

static void layoutSlots( drv_model_t * t_m ) {

  t_m->inBase    = t_m->paramCount;
  t_m->outBase   = (uint8_t)( t_m->inBase + t_m->inCount );
  t_m->varBase   = (uint8_t)( t_m->outBase + t_m->outCount );
  t_m->localBase = (uint8_t)( t_m->varBase + t_m->varCount );
  t_m->slotCount = (uint8_t)( t_m->localBase + t_m->localCount );
}

static void loadAll( drv_build_t * t_b, bool t_keepTests ) {

  checkHeader( t_b );
  checkI2c( t_b );
  readParams( t_b );
  readDisplay( t_b );
  readPorts( t_b );
  readSafe( t_b );
  readVars( t_b );
  readTiming( t_b );
  readNamedSeqs( t_b );
  if ( 0 == t_b->errors && drvCollectSymbols( t_b ) ) {

    layoutSlots( t_b->m );
    drvCompileSequences( t_b );
  }
  if ( 0 == t_b->errors ) {

    drvAnalyse( t_b );
    drvBuildDescriptor( t_b );
  }
  const cJSON * tests = jsonGet( t_b->root, "tests" );
  if ( tests && !cJSON_IsArray( tests ) ) {

    drvFail( t_b, "/tests", 0, "\"tests\" must be a list of test vectors" );
  }
  if ( t_keepTests && tests ) {

    t_b->m->tests = cJSON_DetachItemViaPointer( (cJSON *)t_b->root, (cJSON *)tests );
  }
}

// Reports a JSON syntax error with the line and column of the parser position.
static void syntaxError( problems_t * t_p, const char * t_text ) {

  const char * at   = cJSON_GetErrorPtr();
  int          line = 1, col = 1;
  for ( const char * c = t_text; at && c < at && *c; ++c ) {

    line += '\n' == *c;
    col   = '\n' == *c ? 1 : col + 1;
  }
  problem_t * p = problemsAdd( t_p, SEV_ERROR, "driver", "Not valid JSON (line %d, column %d)", line, col );
  problemSetPath( p, "", col );
}

// cJSON leaves items out when an allocation fails, so whatever was built (and reported) is not the driver.
static err_t outOfMemory( problems_t * t_p, const problems_t * t_before ) {

  *t_p = *t_before;
  problemSetPath( problemsAdd( t_p, SEV_ERROR, "driver", "Not enough memory to load the driver" ), "", 0 );
  return ERR_NO_MEMORY;
}

err_t drvLoad( const char * t_text, size_t t_len, bool t_keepTests, drv_model_t ** t_out, problems_t * t_problems ) {

  problem_t  local[4];
  problems_t own;
  if ( !t_problems ) {

    problemsInit( &own, local, 4 );
    t_problems = &own;
  }
  *t_out = NULL;
  if ( t_len > kMaxDriverBytes ) {

    problemSetPath( problemsAdd( t_problems, SEV_ERROR, "driver", "Driver file larger than %d bytes", kMaxDriverBytes ), "", 0 );
    return ERR_TOO_LARGE;
  }
  problems_t    before = *t_problems;
  uint32_t      failed = memFailCount();
  cJSON *       root   = jsonParse( t_text, t_len );
  drv_model_t * m      = root ? memCalloc( sizeof *m, MEM_BIG ) : NULL;
  drv_build_t * b      = m ? memCalloc( sizeof *b, MEM_BIG ) : NULL;
  err_t         err    = ERR_INVALID_DRIVER;
  if ( !root && failed == memFailCount() ) syntaxError( t_problems, t_text );
  else if ( root && !cJSON_IsObject( root ) ) problemSetPath( problemsAdd( t_problems, SEV_ERROR, "driver", "A driver file is a JSON object" ), "", 0 );
  else if ( b ) {

    b->m = m, b->p = t_problems, b->root = root;
    drvAddString( b, "" );  // offset 0 = empty string
    loadAll( b, t_keepTests );
    err = b->errors ? ERR_INVALID_DRIVER : ERR_OK;
  }
  err = failed != memFailCount() ? outOfMemory( t_problems, &before ) : err;
  memFree( b );
  cJSON_Delete( root );
  if ( ERR_OK != err ) {

    drvModelFree( m );
    return err;
  }
  *t_out = m;
  return ERR_OK;
}

void drvModelFree( drv_model_t * t_m ) {

  if ( !t_m ) {

    return;
  }
  memFree( t_m->ops );
  memFree( t_m->tpls );
  memFree( t_m->segs );
  memFree( t_m->sets );
  memFree( t_m->exprs );
  memFree( t_m->code );
  memFree( t_m->strings );
  cJSON_Delete( t_m->descriptor );
  cJSON_Delete( t_m->tests );
  memFree( t_m );
}
