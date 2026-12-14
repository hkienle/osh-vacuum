// drv_load.c – Loader entry point: top-level keys, addresses, parameters, ports, vars and profiles of a driver file
// (PLAN §5.3). Ops are compiled by drv_compile, the descriptor is built by drv_desc. A file with a "code" block is a
// code package (package-1, M23 contract §2.6): the same header, bus, ports, parameters and safe bytes, no sequences.
#include "driver/drv_load.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/codec.h"
#include "base/json.h"
#include "base/mem.h"
#include "caznic/limits.h"
#include "driver/drv_build.h"
#include "driver/drv_display.h"
#include "graph/node.h"
#include "graph/params.h"
#include "services/i2cbus.h"
#include "services/spibus.h"
#include "services/uartport.h"

static const char * const kKinds[]     = { "sensor", "input", "display", "light", "io", "actuator" };
static const char * const kPkgKinds[]  = { "sensor", "input", "light", "io", "actuator" };  // plus "logic" (bus none)
// Instance parameters, and those the loader adds to display drivers (drv_display.h).
static const char * const kReserved[]  = { "addr",    "mux_ch",  "cs",        "text_size", "decimals", "screen1", "screen2",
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
    if ( t_b->strLen ) memcpy( next, t_b->m->strings, t_b->strLen );  // strings is NULL before the first one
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
  if ( !m->isCode && jsonNum( r, "requires", 1 ) > kDrvCaps ) {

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
  if ( kind && !m->isCode && !oneOf( kind, kKinds, sizeof kKinds / sizeof kKinds[0] ) ) {

    drvFail( t_b, "/category", 0, "category must be sensor, input, display, light, io or actuator" );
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

// Unknown members of a bus object are refused (a misspelt "hz" must not fall back to the default silently).
static void onlyKeys( drv_build_t * t_b, const cJSON * t_o, const char * t_path, const char * t_keys ) {

  const cJSON * it;
  cJSON_ArrayForEach( it, t_o ) {

    char word[24];
    snprintf( word, sizeof word, " %.20s ", it->string );
    if ( !strstr( t_keys, word ) ) {

      drvFail( t_b, t_path, 0, "unknown key \"%.20s\" (allowed:%s)", it->string, t_keys );
    }
  }
}

static double currentMa( drv_build_t * t_b, const cJSON * t_bus, const char * t_path ) {

  double ma = jsonNum( t_bus, "current_ma", 0 );
  if ( ma < 0 || ma > 250 ) {

    drvFail( t_b, t_path, 0, "current_ma must be between 0 and 250" );
  }
  return ma;
}

// "io10" → 0, "io2" → 1, else -1.
static int pinIndex( const char * t_s ) { return !t_s ? -1 : 0 == strcmp( t_s, "io10" ) ? 0 : 0 == strcmp( t_s, "io2" ) ? 1 : -1; }

static void checkSpi( drv_build_t * t_b, const cJSON * t_spi ) {

  drv_spi_t *   s    = &t_b->m->spi;
  const cJSON * mode = jsonGet( t_spi, "mode" );
  const cJSON * dc   = jsonGet( t_spi, "dc" );
  double        hz   = jsonNum( t_spi, "hz", 1000000 );
  int           cs   = pinIndex( jsonStr( t_spi, "cs", "io10" ) );
  onlyKeys( t_b, t_spi, "/spi", " hz mode cs dc current_ma " );
  if ( hz < kSpiMinHz || hz > kSpiMaxHz ) {

    drvFail( t_b, "/spi/hz", 0, "hz must be between %d and %d", kSpiMinHz, kSpiMaxHz );
  }
  if ( mode && ( !jsonIsInt( mode ) || mode->valueint < 0 || mode->valueint > 3 ) ) {

    drvFail( t_b, "/spi/mode", 0, "mode is 0, 1, 2 or 3" );
  }
  if ( cs < 0 ) {

    drvFail( t_b, "/spi/cs", 0, "cs is \"io10\" or \"io2\"" );
  }
  if ( dc && !( cJSON_IsString( dc ) && 0 == strcmp( dc->valuestring, "io2" ) ) ) {

    drvFail( t_b, "/spi/dc", 0, "dc is \"io2\" (the only free pin for it)" );
  }
  if ( dc && 1 == cs ) {

    drvFail( t_b, "/spi", 0, "IO2 cannot be both the chip select and D/C" );
  }
  currentMa( t_b, t_spi, "/spi/current_ma" );
  t_b->m->bus = DRV_BUS_SPI;
  s->hz       = hz >= kSpiMinHz && hz <= kSpiMaxHz ? (uint32_t)hz : 1000000u;
  s->mode     = jsonIsInt( mode ) && mode->valueint >= 0 && mode->valueint <= 3 ? (uint8_t)mode->valueint : 0;
  s->cs       = cs > 0 ? 1 : 0;
  s->dc       = NULL != dc;
}

static void checkUart( drv_build_t * t_b, const cJSON * t_uart ) {

  drv_uart_t *   u    = &t_b->m->uart;
  uartport_cfg_t c    = { 0 };
  const cJSON *  baud = jsonGet( t_uart, "baud" );
  const cJSON *  rs   = jsonGet( t_uart, "rs485" );
  onlyKeys( t_b, t_uart, "/uart", " baud format port rs485 current_ma " );
  if ( !jsonIsInt( baud ) || baud->valuedouble < kUartMinBaud || baud->valuedouble > kUartMaxBaud ) {

    drvFail( t_b, "/uart/baud", 0, "baud is required, %d to %d", kUartMinBaud, kUartMaxBaud );
  }
  if ( !uartportParseFormat( jsonStr( t_uart, "format", "8N1" ), &c ) ) {

    drvFail( t_b, "/uart/format", 0, "format is data bits, parity, stop bits: \"8N1\", \"8E1\", \"7E1\", \"8N2\" …" );
  }
  if ( 0 != strcmp( jsonStr( t_uart, "port", "j40" ), "j40" ) ) {

    drvFail( t_b, "/uart/port", 0, "port is \"j40\" (the motor owns J61)" );
  }
  if ( rs && !cJSON_IsBool( rs ) ) {

    drvFail( t_b, "/uart/rs485", 0, "rs485 is true or false" );
  }
  currentMa( t_b, t_uart, "/uart/current_ma" );
  t_b->m->bus = DRV_BUS_UART;
  u->baud     = jsonIsInt( baud ) && baud->valuedouble >= kUartMinBaud && baud->valuedouble <= kUartMaxBaud ? (uint32_t)baud->valuedouble : 9600u;
  u->dataBits = c.dataBits ? c.dataBits : 8;
  u->parity   = c.parity ? c.parity : 'N';
  u->stopBits = c.stopBits ? c.stopBits : 1;
  u->rs485    = cJSON_IsTrue( rs );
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
  if ( speed < kI2cDevMinHz || speed > kI2cBusMaxHz ) {

    drvFail( t_b, "/i2c/speed", 0, "speed must be between %d and %d Hz", kI2cDevMinHz, kI2cBusMaxHz );
  }
  currentMa( t_b, i2c, "/i2c/current_ma" );
  t_b->m->speedHz = speed >= kI2cDevMinHz && speed <= kI2cBusMaxHz ? (uint32_t)speed : 400000u;
}

// Exactly one bus: "i2c" (Qwiic), "spi" or "uart" (J40).
static void checkBus( drv_build_t * t_b ) {

  const cJSON * spi  = jsonGet( t_b->root, "spi" );
  const cJSON * uart = jsonGet( t_b->root, "uart" );
  int           n    = ( NULL != jsonGet( t_b->root, "i2c" ) ) + ( NULL != spi ) + ( NULL != uart );
  if ( n > 1 ) {

    drvFail( t_b, "", 0, "a driver talks over one bus: \"i2c\", \"spi\" or \"uart\", not several" );
  }
  if ( spi && cJSON_IsObject( spi ) ) {

    checkSpi( t_b, spi );
  }
  else if ( uart && cJSON_IsObject( uart ) ) {

    checkUart( t_b, uart );
  }
  else if ( spi || uart ) {

    drvFail( t_b, spi ? "/spi" : "/uart", 0, "must be an object of bus settings" );
  }
  else if ( jsonGet( t_b->root, "i2c" ) ) {

    checkI2c( t_b );
  }
  else {

    drvFail( t_b, "/i2c", 0, "a driver needs its bus: \"i2c\" with \"addr\" (Qwiic), or \"spi\" or \"uart\" (J40)" );
  }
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

// A code package's text parameter: { "type": "text", "default": "…", "max_len": 1–31 }.
static uint8_t textParam( drv_build_t * t_b, const cJSON * t_p, const char * t_path ) {

  const cJSON * maxLen = jsonGet( t_p, "max_len" );
  const cJSON * def    = jsonGet( t_p, "default" );
  if ( !jsonIsInt( maxLen ) || maxLen->valueint < 1 || maxLen->valueint >= kTextMax ) {

    drvFail( t_b, t_path, 0, "a text parameter needs max_len from 1 to %d", kTextMax - 1 );
    return kTextMax - 1;
  }
  if ( !cJSON_IsString( def ) || strlen( def->valuestring ) > (size_t)maxLen->valueint ) {

    drvFail( t_b, t_path, 0, "a text parameter needs a default of at most max_len bytes" );
  }
  return (uint8_t)maxLen->valueint;
}

static void readParams( drv_build_t * t_b ) {

  static const char * const kTypes[] = { "num", "bool", "enum", "color", "text" };
  static const uint8_t      kPt[]    = { PT_NUM, PT_BOOL, PT_ENUM, PT_COLOR, PT_TEXT };
  size_t                    types    = t_b->m->isCode ? 5 : 4;  // text parameters only in code packages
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
    const char * type = jsonStr( it, "type", "" );
    if ( !oneOf( type, kTypes, types ) ) {

      drvFail( t_b, path, 0, t_b->m->isCode ? "parameters are num, bool, enum, color or text" : "driver parameters are num, bool, enum or color" );
    }
    uint8_t n = t_b->m->paramCount;
    for ( size_t j = 0; j < types; ++j ) {

      t_b->m->paramType[n] = 0 == strcmp( type, kTypes[j] ) ? kPt[j] : t_b->m->paramType[n];
    }
    if ( PT_TEXT == t_b->m->paramType[n] ) {

      t_b->m->paramTextMax[n] = textParam( t_b, it, path );
    }
    strCopy( t_b->params[n], kDrvNameMax + 1, id );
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
  bool textOk = m->isCode && !t_input;  // a code package's outputs may be text
  if ( !valueTypeParse( jsonStr( t_port, "type", "" ), &type ) || ( VAL_TEXT == type && !textOk ) ) {

    drvFail( t_b, t_path, 0, textOk ? "outputs are num, bool, color or text" : m->isCode ? "inputs are num, bool or color" : "driver ports are num, bool or color" );
    type = VAL_NUM;
  }
  strCopy( p->id, sizeof p->id, id );
  p->type = (uint8_t)type;
  p->def  = VAL_NUM == type ? NAN : 0;  // text outputs: unused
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
  const char * layout = jsonStr( d, "layout", "pages" );
  bool         rgb    = 0 == strcmp( layout, "rgb565" );
  if ( ( !rgb && 0 != strcmp( layout, "pages" ) ) || fps < 1 || fps > 30 ) {

    drvFail( t_b, "/display", 0, "layout must be \"pages\" or \"rgb565\", and max_fps 1–30" );
  }
  if ( rgb && ( DRV_BUS_SPI != m->bus || !m->spi.dc ) ) {

    drvFail( t_b, "/display/layout", 0, "rgb565 is for SPI displays with a D/C line (\"spi\": { \"dc\": \"io2\" })" );
  }
  if ( !rgb && ( jsonGet( d, "fg" ) || jsonGet( d, "bg" ) ) ) {

    drvFail( t_b, "/display", 0, "fg and bg are colours of the rgb565 layout" );
  }
  m->display.layout = rgb ? DRV_LAYOUT_RGB565 : DRV_LAYOUT_PAGES;
  m->display.fg565  = 0xFFFF;
  m->display.bg565  = 0x0000;
  for ( int k = 0; k < 2 && rgb; ++k ) {

    const char * key = k ? "bg" : "fg";
    uint32_t     rgb888;
    if ( !jsonGet( d, key ) ) {

      continue;
    }
    if ( !cJSON_IsString( jsonGet( d, key ) ) || !valueColorParse( jsonStr( d, key, "" ), &rgb888 ) ) {

      drvFail( t_b, k ? "/display/bg" : "/display/fg", 0, "a colour such as \"#FFB000\"" );
      continue;
    }
    uint16_t c = (uint16_t)( ( ( rgb888 >> 8 ) & 0xF800 ) | ( ( rgb888 >> 5 ) & 0x07E0 ) | ( ( rgb888 >> 3 ) & 0x001F ) );
    *( k ? &m->display.bg565 : &m->display.fg565 ) = c;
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

// ---------------------------------------------------------------- actuators (proposal §2.5)

// True if some test vector has a "safe" transcript (the bytes that hold the actuator, proven).
static bool safeVector( const cJSON * t_tests ) {

  const cJSON * it;
  const cJSON * list = cJSON_IsArray( t_tests ) ? t_tests : NULL;
  cJSON_ArrayForEach( it, list ) {

    if ( cJSON_IsArray( jsonGet( it, "safe" ) ) ) {

      return true;
    }
  }
  return false;
}

// "actuator": { "moves": "the relays", "safe": ["{unit} 0F 00 00 00 04 01 00 {crc:modbus}"] }. The templates are
// compiled with the sequences (drv_compile).
static void readActuator( drv_build_t * t_b ) {

  const cJSON * a = jsonGet( t_b->root, "actuator" );
  drv_model_t * m = t_b->m;
  if ( !a ) {

    if ( 0 == strcmp( m->kind, "actuator" ) ) {

      drvFail( t_b, "/category", 0, "an actuator driver needs an \"actuator\" block: what it moves and its safe bytes" );
    }
    return;
  }
  if ( !cJSON_IsObject( a ) ) {

    drvFail( t_b, "/actuator", 0, "\"actuator\" is an object: { \"moves\": …, \"safe\": [...] }" );
    return;
  }
  onlyKeys( t_b, a, "/actuator", " moves safe " );
  m->actuator       = true;
  // A level-1 firmware ignores unknown top-level keys: without this it would run the driver with no hold and no
  // safe bytes. Code packages need the "code" capability, which no such firmware has.
  if ( !m->isCode && jsonNum( t_b->root, "requires", 1 ) < kDrvCapsActuator ) {

    drvFail( t_b, "/requires", 0, "an actuator driver says \"requires\": %d, so a firmware without the hold refuses it", kDrvCapsActuator );
  }
  const char * what = needString( t_b, a, "moves", "/actuator/moves", 40, true );
  if ( what && strlen( what ) < 3 ) {

    drvFail( t_b, "/actuator/moves", 0, "\"moves\" names what it moves, such as \"the lid servo\"" );
  }
  m->moves          = drvAddString( t_b, what ? what : "" );
  const cJSON * safe = jsonGet( a, "safe" );
  int           n    = cJSON_IsArray( safe ) ? cJSON_GetArraySize( safe ) : 0;
  if ( n < 1 || n > kDrvMaxSafe ) {

    drvFail( t_b, "/actuator/safe", 0, "\"safe\" lists 1 to %d byte templates: what the host sends to hold the actuator", kDrvMaxSafe );
  }
  if ( m->isDisplay ) {

    drvFail( t_b, "/actuator", 0, "a display is not an actuator" );
  }
  if ( !m->isCode && !jsonGet( t_b->root, "write" ) ) {

    drvFail( t_b, "/actuator", 0, "an actuator moves in its \"write\" sequence, which is missing" );
  }
  if ( m->isCode && ( 0 != strcmp( m->kind, "actuator" ) || DRV_BUS_NONE == m->bus ) ) {

    drvFail( t_b, "/actuator", 0, "only a package with category \"actuator\" and a bus has an \"actuator\" block" );
  }
  if ( !safeVector( jsonGet( t_b->root, "tests" ) ) ) {

    drvFail( t_b, "/actuator/safe", 0, "an actuator needs a test vector with a \"safe\" transcript proving these bytes" );
  }
}

static void layoutSlots( drv_model_t * t_m ) {

  t_m->inBase    = t_m->paramCount;
  t_m->outBase   = (uint8_t)( t_m->inBase + t_m->inCount );
  t_m->varBase   = (uint8_t)( t_m->outBase + t_m->outCount );
  t_m->localBase = (uint8_t)( t_m->varBase + t_m->varCount );
  t_m->slotCount = (uint8_t)( t_m->localBase + t_m->localCount );
}

// ---------------------------------------------------------------- code packages (M23 contract §2.6)

static const char kPkgKeys[] = " $schema driver id version name summary search vendor links dashboard bus i2c spi uart "
                               "category period_ms write params inputs outputs safe actuator code tests ";
static const char * const kPkgForbidden[] = { "requires", "vars", "detect", "init", "poll", "deinit", "seq", "display" };

static void checkPackageKeys( drv_build_t * t_b ) {

  const cJSON * it;
  cJSON_ArrayForEach( it, t_b->root ) {

    char path[40];
    snprintf( path, sizeof path, "/%.30s", it->string );
    if ( oneOf( it->string, kPkgForbidden, sizeof kPkgForbidden / sizeof kPkgForbidden[0] ) ) {

      drvFail( t_b, path, 0, "\"%s\" is not part of a code package: its code does that", it->string );
    }
    else {

      char word[40];
      snprintf( word, sizeof word, " %.30s ", it->string );
      if ( !strstr( kPkgKeys, word ) ) {

        drvFail( t_b, path, 0, "unknown key \"%.30s\"", it->string );
      }
    }
  }
}

// "bus" names it; exactly the matching object follows (none for "none"). SPI has no D/C line in packages.
static void checkPackageBus( drv_build_t * t_b ) {

  static const char * const kBuses[] = { "i2c", "spi", "uart", "none" };
  const char *              bus      = jsonStr( t_b->root, "bus", NULL );
  int                       k        = -1;
  for ( int j = 0; bus && j < 4; ++j ) {

    k = 0 == strcmp( bus, kBuses[j] ) ? j : k;
  }
  if ( k < 0 ) {

    drvFail( t_b, "/bus", 0, "\"bus\" is required: \"i2c\", \"spi\", \"uart\" or \"none\"" );
    return;
  }
  for ( int j = 0; j < 3; ++j ) {

    char path[8];
    snprintf( path, sizeof path, "/%s", kBuses[j] );
    if ( j != k && jsonGet( t_b->root, kBuses[j] ) ) {

      drvFail( t_b, path, 0, "\"%s\" belongs to bus \"%s\", this package uses \"%s\"", kBuses[j], kBuses[j], bus );
    }
  }
  const cJSON * obj = DRV_BUS_NONE == k ? NULL : jsonGet( t_b->root, kBuses[k] );
  if ( DRV_BUS_NONE == k ) {

    t_b->m->bus = DRV_BUS_NONE;
  }
  else if ( !cJSON_IsObject( obj ) ) {

    drvFail( t_b, k == DRV_BUS_I2C ? "/i2c" : k == DRV_BUS_SPI ? "/spi" : "/uart", 0, "bus \"%s\" needs its \"%s\" settings object", bus, bus );
  }
  else if ( DRV_BUS_I2C == k ) {

    checkI2c( t_b );
  }
  else if ( DRV_BUS_SPI == k ) {

    if ( jsonGet( obj, "dc" ) ) {

      drvFail( t_b, "/spi/dc", 0, "a code package has no D/C line" );
    }
    checkSpi( t_b, obj );
  }
  else {

    checkUart( t_b, obj );
  }
}

static void checkPackageCategory( drv_build_t * t_b ) {

  drv_model_t * m = t_b->m;
  if ( !m->kind[0] ) {

    return;  // missing: reported by checkHeader
  }
  if ( DRV_BUS_NONE == m->bus && 0 != strcmp( m->kind, "logic" ) ) {

    drvFail( t_b, "/category", 0, "a package with bus \"none\" has category \"logic\"" );
  }
  else if ( DRV_BUS_NONE != m->bus && !oneOf( m->kind, kPkgKinds, sizeof kPkgKinds / sizeof kPkgKinds[0] ) ) {

    drvFail( t_b, "/category", 0, "category must be sensor, input, light, io or actuator (logic is for bus \"none\")" );
  }
}

static void readPeriod( drv_build_t * t_b ) {

  const cJSON * p     = jsonGet( t_b->root, "period_ms" );
  const cJSON * write = jsonGet( t_b->root, "write" );
  if ( !jsonIsInt( p ) || p->valuedouble < kDrvMinPollMs || p->valuedouble > 60000 ) {

    drvFail( t_b, "/period_ms", 0, "period_ms is required, an integer from %d to 60000", kDrvMinPollMs );
  }
  t_b->m->periodMs    = jsonIsInt( p ) && p->valuedouble >= kDrvMinPollMs && p->valuedouble <= 60000 ? (uint32_t)p->valuedouble : 100u;
  t_b->m->pollEveryMs = t_b->m->periodMs;
  if ( !write ) {

    return;
  }
  const cJSON * minMs = jsonGet( write, "min_ms" );
  if ( !cJSON_IsObject( write ) ) {

    drvFail( t_b, "/write", 0, "\"write\" is { \"min_ms\": 0–60000 }" );
    return;
  }
  onlyKeys( t_b, write, "/write", " min_ms " );
  if ( minMs && ( !jsonIsInt( minMs ) || minMs->valuedouble < 0 || minMs->valuedouble > 60000 ) ) {

    drvFail( t_b, "/write/min_ms", 0, "min_ms must be an integer from 0 to 60000" );
  }
  t_b->m->writeMinMs = jsonIsInt( minMs ) && minMs->valuedouble > 0 && minMs->valuedouble <= 60000 ? (uint32_t)minMs->valuedouble : 0;
}

static void readCode( drv_build_t * t_b ) {

  const cJSON * code = jsonGet( t_b->root, "code" );
  const cJSON * abi  = jsonGet( code, "abi" );
  const cJSON * sha  = jsonGet( code, "wasm_sha256" );
  const cJSON * nat  = jsonGet( code, "native" );
  if ( !cJSON_IsObject( code ) ) {

    drvFail( t_b, "/code", 0, "\"code\" is { \"abi\": 1, \"wasm_sha256\": \"…\" }" );
    return;
  }
  onlyKeys( t_b, code, "/code", " abi wasm_sha256 native " );
  if ( !jsonIsInt( abi ) || 1 != abi->valueint ) {

    drvFail( t_b, "/code/abi", 0, "abi must be 1 (the code interface of this firmware)" );
  }
  if ( !cJSON_IsString( sha ) || !codecSha256HexValid( sha->valuestring ) ) {

    drvFail( t_b, "/code/wasm_sha256", 0, "wasm_sha256 is the SHA-256 of the module: 64 lower-case hex digits" );
  }
  if ( nat && !cJSON_IsBool( nat ) ) {

    drvFail( t_b, "/code/native", 0, "native is true or false" );
  }
  strCopy( t_b->m->sha256, sizeof t_b->m->sha256, cJSON_IsString( sha ) ? sha->valuestring : "" );
  t_b->m->codeNative = cJSON_IsTrue( nat );
}

static void readPackageTests( drv_build_t * t_b ) {

  const cJSON * tests = jsonGet( t_b->root, "tests" );
  if ( !cJSON_IsArray( tests ) || 0 == cJSON_GetArraySize( tests ) ) {

    drvFail( t_b, "/tests", 0, "a code package needs \"tests\": at least one test vector" );
  }
}

static void loadPackage( drv_build_t * t_b ) {

  checkPackageKeys( t_b );
  checkHeader( t_b );
  checkPackageBus( t_b );
  checkPackageCategory( t_b );
  readPeriod( t_b );
  readParams( t_b );
  readActuator( t_b );
  readPorts( t_b );
  readSafe( t_b );
  readCode( t_b );
  readPackageTests( t_b );
  t_b->m->commands = DRV_BUS_NONE != t_b->m->bus;  // code is opaque: it can send anything to its device
  t_b->m->speedHz  = DRV_BUS_I2C == t_b->m->bus ? t_b->m->speedHz : 0;
  if ( 0 == t_b->errors && drvCollectSymbols( t_b ) ) {

    layoutSlots( t_b->m );
    drvCompileSequences( t_b );  // no sequences: the safe templates only
  }
  if ( 0 == t_b->errors ) {

    drvBuildDescriptor( t_b );
  }
}

static void loadAll( drv_build_t * t_b, bool t_keepTests ) {

  t_b->m->isCode = NULL != jsonGet( t_b->root, "code" );
  if ( t_b->m->isCode ) {

    loadPackage( t_b );
    const cJSON * tests = jsonGet( t_b->root, "tests" );
    if ( t_keepTests && cJSON_IsArray( tests ) ) {

      t_b->m->tests = cJSON_DetachItemViaPointer( (cJSON *)t_b->root, (cJSON *)tests );
    }
    return;
  }
  checkHeader( t_b );
  checkBus( t_b );
  readParams( t_b );
  readDisplay( t_b );
  readActuator( t_b );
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
