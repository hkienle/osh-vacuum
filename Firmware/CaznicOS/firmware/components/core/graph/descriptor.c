// descriptor.c – Node type descriptor JSON → node_desc_t, with every check of the descriptor format.
// The published form is documented in docs/NODES.md and docs/PROTOCOL.md (catalog.get).
#include "graph/descriptor.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "base/json.h"
#include "base/mem.h"
#include "graph/params.h"

const char * const g_nodeCategories[kCategoryCount] = { "input", "output", "device",     "logic",   "custom",
                                                        "math",  "time",   "color_text", "constant" };

// Units of PLAN §4.2 (UTF-8).
static const char * const kUnits[] = { "V",  "A", "W", "°C", "rpm", "mm", "lx", "hPa", "g",     "°/s",
                                       "µT", "°", "s", "ms", "h",   "Hz", "%",  "1/s", "steps", "ppm" };

typedef struct {
  problems_t * problems;
  bool         ok;
} check_t;

typedef cJSON_bool ( *json_is_t )( const cJSON * const t_item );

static void fail( check_t * t_c, const char * t_path, const char * t_fmt, ... ) __attribute__( ( format( printf, 3, 4 ) ) );

static void fail( check_t * t_c, const char * t_path, const char * t_fmt, ... ) {

  va_list ap;
  va_start( ap, t_fmt );
  problem_t * p = problemsAddV( t_c->problems, SEV_ERROR, "descriptor", t_fmt, ap );
  va_end( ap );
  problemSetPath( p, t_path, 0 );
  t_c->ok = false;
}

// Fails if t_key is present but not of the expected JSON type.
static void optional( check_t * t_c, const cJSON * t_obj, const char * t_key, const char * t_path, json_is_t t_is,
                      const char * t_what ) {

  const cJSON * v = jsonGet( t_obj, t_key );
  if ( v && !t_is( v ) ) {

    char path[64];
    snprintf( path, sizeof path, "%s/%s", t_path, t_key );
    fail( t_c, path, "%s must be %s", t_key, t_what );
  }
}

// Search words (`search`): a list of short texts.
static cJSON_bool isWordList( const cJSON * const t_v ) {

  if ( !cJSON_IsArray( t_v ) ) {

    return false;
  }
  const cJSON * w;
  cJSON_ArrayForEach( w, t_v ) {

    if ( !cJSON_IsString( w ) || !w->valuestring[0] || strlen( w->valuestring ) > 32 ) {

      return false;
    }
  }
  return true;
}

bool descriptorUnitKnown( const char * t_unit ) {

  if ( !t_unit || !t_unit[0] ) {

    return true;
  }
  for ( size_t k = 0; k < sizeof kUnits / sizeof kUnits[0]; ++k ) {

    if ( 0 == strcmp( kUnits[k], t_unit ) ) {

      return true;
    }
  }
  return false;
}

// ---------------------------------------------------------------- header

static bool categoryKnown( const char * t_cat ) {

  for ( int k = 0; t_cat && k < kCategoryCount; ++k ) {

    if ( 0 == strcmp( g_nodeCategories[k], t_cat ) ) {

      return true;
    }
  }
  return false;
}

static void checkHeader( check_t * t_c, const cJSON * t_j, node_desc_t * t_d ) {

  t_d->name     = jsonStr( t_j, "name", "" );
  t_d->category = jsonStr( t_j, "category", "" );
  if ( !t_d->name[0] || strlen( t_d->name ) > kCfgNameMax ) {

    fail( t_c, "/name", "name must be 1 to %d characters", kCfgNameMax );
  }
  if ( !categoryKnown( t_d->category ) ) {

    fail( t_c, "/category", "category \"%s\" is not one of the palette categories", t_d->category );
  }
  if ( !cJSON_IsString( jsonGet( t_j, "summary" ) ) ) {

    fail( t_c, "/summary", "summary is required" );
  }
  optional( t_c, t_j, "info", "", cJSON_IsString, "a string" );
  optional( t_c, t_j, "expert", "", cJSON_IsBool, "true or false" );
  optional( t_c, t_j, "wide", "", cJSON_IsBool, "true or false" );
  optional( t_c, t_j, "search", "", isWordList, "a list of words (1 to 32 characters)" );
  optional( t_c, t_j, "breaks_loops", "", cJSON_IsBool, "true or false" );
  const cJSON * dash = jsonGet( t_j, "dashboard" );
  if ( dash && !cJSON_IsString( jsonGet( dash, "widget" ) ) ) {

    fail( t_c, "/dashboard", "dashboard must be an object with a widget name" );
  }
  t_d->sideEffect = 0 == strcmp( t_d->category, "output" ) || 0 == strcmp( t_d->category, "device" );
}

// ---------------------------------------------------------------- ports

static void parsePortFormat( check_t * t_c, const cJSON * t_it, const char * t_path, port_desc_t * t_p ) {

  char          path[64];
  const cJSON * u     = jsonGet( t_it, "unit" );
  const char *  unit  = cJSON_IsString( u ) ? u->valuestring : ( u ? "?" : "" );
  const cJSON * range = jsonGet( t_it, "range" );
  double        dec   = jsonNum( t_it, "decimals", 0 );
  if ( !descriptorUnitKnown( unit ) ) {

    snprintf( path, sizeof path, "%s/unit", t_path );
    fail( t_c, path, "unit \"%s\" is not one of the known units", unit );
  }
  valueTextFromUtf8( unit, t_p->unit, sizeof t_p->unit );
  if ( range && ( 2 != cJSON_GetArraySize( range ) || !cJSON_IsNumber( range->child ) ||
                  !cJSON_IsNumber( range->child->next ) || range->child->valuedouble >= range->child->next->valuedouble ) ) {

    snprintf( path, sizeof path, "%s/range", t_path );
    fail( t_c, path, "range must be [low, high] with low < high" );
  }
  if ( dec < 0 || dec > 6 || dec != (int)dec || ( jsonGet( t_it, "decimals" ) && !cJSON_IsNumber( jsonGet( t_it, "decimals" ) ) ) ) {

    snprintf( path, sizeof path, "%s/decimals", t_path );
    fail( t_c, path, "decimals must be an integer from 0 to 6" );
  }
  t_p->decimals = (uint8_t)( dec >= 0 && dec <= 6 ? dec : 0 );
}

static void parsePortDefault( check_t * t_c, const cJSON * t_it, const char * t_path, port_desc_t * t_p ) {

  switch ( t_p->type ) {

    case VAL_NUM:   t_p->def = valueNum( 0 ); break;
    case VAL_BOOL:  t_p->def = valueBool( false ); break;
    case VAL_COLOR: t_p->def = valueColor( 0 ); break;
    default:        t_p->def = valueText( t_p->defText ); break;
  }
  const cJSON * def = jsonGet( t_it, "default" );
  if ( def && ( cJSON_IsNull( def ) || !jsonToValue( def, (val_type_t)t_p->type, &t_p->def, t_p->defText ) ) ) {

    char path[64];
    snprintf( path, sizeof path, "%s/default", t_path );
    fail( t_c, path, "default does not match the port type" );
  }
}

static void parsePort( check_t * t_c, const cJSON * t_it, const char * t_path, port_desc_t * t_p ) {

  char       path[64];
  val_type_t type = VAL_NUM;
  t_p->param      = -1;
  t_p->id         = jsonStr( t_it, "id", "" );
  if ( !nodeIdValid( t_p->id ) ) {

    snprintf( path, sizeof path, "%s/id", t_path );
    fail( t_c, path, "port id \"%s\" must match [a-z][a-z0-9_]{0,15}", t_p->id );
  }
  if ( !jsonStr( t_it, "name", "" )[0] ) {

    snprintf( path, sizeof path, "%s/name", t_path );
    fail( t_c, path, "port name is required" );
  }
  if ( !valueTypeParse( jsonStr( t_it, "type", "" ), &type ) ) {

    snprintf( path, sizeof path, "%s/type", t_path );
    fail( t_c, path, "port type must be num, bool, color or text" );
  }
  t_p->type  = (uint8_t)type;
  t_p->pulse = jsonBool( t_it, "pulse", false );
  if ( t_p->pulse && VAL_BOOL != type ) {

    snprintf( path, sizeof path, "%s/pulse", t_path );
    fail( t_c, path, "only bool ports can be pulses" );
  }
  optional( t_c, t_it, "pulse", t_path, cJSON_IsBool, "true or false" );
  t_p->live = jsonBool( t_it, "live", false );
  optional( t_c, t_it, "live", t_path, cJSON_IsBool, "true or false" );
  optional( t_c, t_it, "widget", t_path, cJSON_IsString, "a string" );
  optional( t_c, t_it, "info", t_path, cJSON_IsString, "a string" );
  optional( t_c, t_it, "expert", t_path, cJSON_IsBool, "true or false" );
  parsePortFormat( t_c, t_it, t_path, t_p );
  parsePortDefault( t_c, t_it, t_path, t_p );
}

static void parsePorts( check_t * t_c, const cJSON * t_arr, const char * t_key, port_desc_t * t_ports ) {

  int           k = 0;
  const cJSON * it;
  cJSON_ArrayForEach( it, t_arr ) {

    char path[64];
    snprintf( path, sizeof path, "/%s/%d", t_key, k );
    if ( !cJSON_IsObject( it ) ) {

      fail( t_c, path, "port must be an object" );
      t_ports[k].id    = "";
      t_ports[k].param = -1;
    }
    else {

      parsePort( t_c, it, path, &t_ports[k] );
    }
    k++;
  }
}

// A port's show_if (shown only while a parameter has a value, as for parameters) and names (its name by the value of a
// parameter, e.g. the slots of a display screen: { "param": "screen1", "by": { "big": "1 · Number" } }).
static void checkPortParamRefs( check_t * t_c, const node_desc_t * t_d, const cJSON * t_it, const char * t_key, uint8_t t_k ) {

  char          path[64];
  const cJSON * s = jsonGet( t_it, "show_if" );
  if ( s && ( paramIndex( t_d, jsonStr( s, "param", "" ) ) < 0 || !jsonGet( s, "is" ) ) ) {

    snprintf( path, sizeof path, "/%s/%u/show_if", t_key, t_k );
    fail( t_c, path, "show_if must name a parameter and a value" );
  }
  const cJSON * n = jsonGet( t_it, "names" );
  if ( !n ) {

    return;
  }
  bool          ok = paramIndex( t_d, jsonStr( n, "param", "" ) ) >= 0 && cJSON_IsObject( jsonGet( n, "by" ) );
  const cJSON * name;
  cJSON_ArrayForEach( name, jsonGet( n, "by" ) ) {

    ok = ok && cJSON_IsString( name ) && name->valuestring[0];
  }
  if ( !ok ) {

    snprintf( path, sizeof path, "/%s/%u/names", t_key, t_k );
    fail( t_c, path, "names must name a parameter and give a name by its value" );
  }
}

// Resolves "param" of inputs (the parameter that holds the default of an unconnected input).
static void linkPortParams( check_t * t_c, node_desc_t * t_d, const cJSON * t_inputs, const cJSON * t_outputs ) {

  for ( uint8_t k = 0; k < t_d->inCount; ++k ) {

    const char * pid = jsonStr( cJSON_GetArrayItem( t_inputs, k ), "param", NULL );
    int          idx = pid ? paramIndex( t_d, pid ) : -1;
    if ( pid && ( idx < 0 || !paramFitsPort( &t_d->params[idx], (val_type_t)t_d->inputs[k].type ) ) ) {

      char path[64];
      snprintf( path, sizeof path, "/inputs/%u/param", k );
      fail( t_c, path, "param \"%s\" must name a parameter of the port's type", pid );
    }
    t_d->inputs[k].param = (int8_t)( idx >= 0 ? idx : -1 );
    checkPortParamRefs( t_c, t_d, cJSON_GetArrayItem( t_inputs, k ), "inputs", k );
  }
  for ( uint8_t k = 0; k < t_d->outCount; ++k ) {

    checkPortParamRefs( t_c, t_d, cJSON_GetArrayItem( t_outputs, k ), "outputs", k );

    if ( jsonGet( cJSON_GetArrayItem( t_outputs, k ), "param" ) ) {

      char path[64];
      snprintf( path, sizeof path, "/outputs/%u/param", k );
      fail( t_c, path, "only inputs take their default from a parameter" );
    }
  }
}

// A collecting input (PLAN §9.6): consecutive inputs of one type that share a "group" name are drawn as one input that
// takes up to kPortGroupMax wires. Outputs are never grouped.
static void checkGroups( check_t * t_c, const node_desc_t * t_d, const cJSON * t_inputs, const cJSON * t_outputs ) {

  char         path[64];
  const char * open    = NULL;  // the group being read
  uint8_t      members = 0;
  for ( uint8_t k = 0; k <= t_d->inCount; ++k ) {

    const cJSON * g    = k < t_d->inCount ? jsonGet( cJSON_GetArrayItem( t_inputs, k ), "group" ) : NULL;
    const char *  name = cJSON_IsString( g ) ? g->valuestring : NULL;
    snprintf( path, sizeof path, "/inputs/%u/group", k );
    if ( g && ( !name || !name[0] || strlen( name ) > kPortGroupNameMax ) ) {

      fail( t_c, path, "group must be a name of 1 to %d characters", kPortGroupNameMax );
    }
    bool same = name && open && 0 == strcmp( name, open );
    if ( same && t_d->inputs[k].type != t_d->inputs[k - 1].type ) {

      fail( t_c, path, "the inputs of a group must have one type" );
    }
    if ( !same && open && ( members < 2 || members > kPortGroupMax ) ) {

      fail( t_c, path, "a group has 2 to %d inputs", kPortGroupMax );
    }
    for ( uint8_t j = 0; name && !same && j + 1 < k; ++j ) {

      const cJSON * earlier = jsonGet( cJSON_GetArrayItem( t_inputs, j ), "group" );
      if ( cJSON_IsString( earlier ) && 0 == strcmp( earlier->valuestring, name ) ) {

        fail( t_c, path, "the inputs of group \"%s\" must follow each other", name );
        break;
      }
    }
    members = same ? members + 1 : 1;
    open    = name;
  }
  for ( uint8_t k = 0; k < t_d->outCount; ++k ) {

    if ( jsonGet( cJSON_GetArrayItem( t_outputs, k ), "group" ) ) {

      snprintf( path, sizeof path, "/outputs/%u/group", k );
      fail( t_c, path, "only inputs can be grouped" );
    }
  }
}

// Inputs and outputs share one allocation (outputs follow inputs), so inputs[k] walks both lists.
static void checkUniquePorts( check_t * t_c, const node_desc_t * t_d ) {

  uint8_t total = t_d->inCount + t_d->outCount;
  for ( uint8_t a = 0; a < total; ++a ) {

    for ( uint8_t b = a + 1; b < total; ++b ) {

      if ( t_d->inputs[a].id[0] && 0 == strcmp( t_d->inputs[a].id, t_d->inputs[b].id ) ) {

        fail( t_c, "/outputs", "port id \"%s\" is used twice (inputs and outputs share one namespace)", t_d->inputs[a].id );
      }
    }
  }
}

// ---------------------------------------------------------------- parameters

static void parseParamBounds( check_t * t_c, const cJSON * t_it, const char * t_path, param_desc_t * t_p ) {

  char          path[64];
  const cJSON * min = jsonGet( t_it, "min" );
  const cJSON * max = jsonGet( t_it, "max" );
  t_p->hasMin       = cJSON_IsNumber( min );
  t_p->hasMax       = cJSON_IsNumber( max );
  t_p->min          = t_p->hasMin ? (float)min->valuedouble : 0.0f;
  t_p->max          = t_p->hasMax ? (float)max->valuedouble : 0.0f;
  if ( ( min && !t_p->hasMin ) || ( max && !t_p->hasMax ) || ( t_p->hasMin && t_p->hasMax && t_p->min > t_p->max ) ) {

    snprintf( path, sizeof path, "%s/min", t_path );
    fail( t_c, path, "min and max must be numbers with min <= max" );
  }
  if ( jsonNum( t_it, "step", 1 ) <= 0 ) {

    snprintf( path, sizeof path, "%s/step", t_path );
    fail( t_c, path, "step must be a positive number" );
  }
  if ( !descriptorUnitKnown( jsonStr( t_it, "unit", "" ) ) ) {

    snprintf( path, sizeof path, "%s/unit", t_path );
    fail( t_c, path, "unit \"%s\" is not one of the known units", jsonStr( t_it, "unit", "" ) );
  }
  double limit  = PT_EXPR == t_p->type ? kExprTextMax : kTextMax;
  double maxLen = jsonNum( t_it, "max_len", limit );
  if ( maxLen < 1 || maxLen > limit || maxLen != (int)maxLen ) {

    snprintf( path, sizeof path, "%s/max_len", t_path );
    fail( t_c, path, "max_len must be an integer from 1 to %d", (int)limit );
  }
  t_p->maxLen = (uint16_t)( maxLen >= 1 && maxLen <= limit ? maxLen : limit );
}

static bool optionValueOk( const param_desc_t * t_p, const cJSON * t_v ) {

  unsigned addr;
  if ( PT_ADDR == t_p->type ) {

    return paramAddrParse( t_v, &addr );
  }
  return cJSON_IsNumber( t_v ) || ( cJSON_IsString( t_v ) && t_v->valuestring[0] && strlen( t_v->valuestring ) <= kTextMax );
}

static bool optionDuplicate( const cJSON * t_opts, const cJSON * t_until, const cJSON * t_v ) {

  for ( const cJSON * o = t_opts->child; o && o != t_until; o = o->next ) {

    if ( cJSON_Compare( jsonGet( o, "v" ), t_v, true ) ) {

      return true;
    }
  }
  return false;
}

static void parseParamOptions( check_t * t_c, const cJSON * t_it, const char * t_path, param_desc_t * t_p ) {

  char          path[64];
  const cJSON * opts = jsonGet( t_it, "options" );
  t_p->options       = opts;
  snprintf( path, sizeof path, "%s/options", t_path );
  if ( PT_ENUM != t_p->type && PT_ADDR != t_p->type ) {

    if ( opts ) {

      fail( t_c, path, "options are only allowed for enum and addr parameters" );
    }
    return;
  }
  if ( !cJSON_IsArray( opts ) || !opts->child ) {

    fail( t_c, path, "options must be a non-empty list of {v, label}" );
    return;
  }
  int           k = 0;
  const cJSON * o;
  cJSON_ArrayForEach( o, opts ) {

    const cJSON * v = jsonGet( o, "v" );
    if ( !cJSON_IsString( jsonGet( o, "label" ) ) || !optionValueOk( t_p, v ) || optionDuplicate( opts, o, v ) ) {

      snprintf( path, sizeof path, "%s/options/%d", t_path, k );
      fail( t_c, path, "option needs a unique value v and a label" );
    }
    k++;
  }
}

static void checkParamDefault( check_t * t_c, const char * t_path, param_desc_t * t_p ) {

  char        str[kExprTextMax + 1];
  char        why[64] = "is missing or invalid";
  param_val_t v       = { 0 };
  v.strCap            = paramStrCap( t_p );
  v.str               = v.strCap ? str : NULL;
  const cJSON * def   = jsonGet( t_p->json, "default" );
  bool          ok    = def ? paramParse( t_p, def, &v, why, sizeof why ) : paramDefault( t_p, &v );
  if ( !ok ) {

    char path[64];
    snprintf( path, sizeof path, "%s/default", t_path );
    fail( t_c, path, "default %s", why );
  }
}

static void parseParam( check_t * t_c, const cJSON * t_it, const char * t_path, param_desc_t * t_p ) {

  char         path[64];
  param_type_t type = PT_NUM;
  t_p->json         = t_it;
  t_p->id           = jsonStr( t_it, "id", "" );
  if ( !nodeIdValid( t_p->id ) ) {

    snprintf( path, sizeof path, "%s/id", t_path );
    fail( t_c, path, "parameter id \"%s\" must match [a-z][a-z0-9_]{0,15}", t_p->id );
  }
  if ( !jsonStr( t_it, "name", "" )[0] ) {

    snprintf( path, sizeof path, "%s/name", t_path );
    fail( t_c, path, "parameter name is required" );
  }
  if ( !paramTypeParse( jsonStr( t_it, "type", "" ), &type ) ) {

    snprintf( path, sizeof path, "%s/type", t_path );
    fail( t_c, path, "parameter type must be num, bool, enum, color, text, num_list, addr or expr" );
  }
  t_p->type     = (uint8_t)type;
  t_p->rebuild  = jsonBool( t_it, "rebuild", false );
  t_p->live     = jsonBool( t_it, "live", false );
  t_p->hardware = jsonBool( t_it, "hardware", false );
  optional( t_c, t_it, "info", t_path, cJSON_IsString, "a string" );
  optional( t_c, t_it, "setting", t_path, cJSON_IsBool, "true or false" );
  optional( t_c, t_it, "expert", t_path, cJSON_IsBool, "true or false" );
  optional( t_c, t_it, "rebuild", t_path, cJSON_IsBool, "true or false" );
  optional( t_c, t_it, "live", t_path, cJSON_IsBool, "true or false" );
  optional( t_c, t_it, "hardware", t_path, cJSON_IsBool, "true or false" );
  parseParamBounds( t_c, t_it, t_path, t_p );
  parseParamOptions( t_c, t_it, t_path, t_p );
  checkParamDefault( t_c, t_path, t_p );
}

static void checkShowIf( check_t * t_c, const node_desc_t * t_d, uint8_t t_k ) {

  const cJSON * s = jsonGet( t_d->params[t_k].json, "show_if" );
  if ( !s ) {

    return;
  }
  int idx = paramIndex( t_d, jsonStr( s, "param", "" ) );
  if ( idx < 0 || idx == t_k || !jsonGet( s, "is" ) ) {

    char path[64];
    snprintf( path, sizeof path, "/params/%u/show_if", t_k );
    fail( t_c, path, "show_if must name another parameter and a value" );
  }
}

static void parseParams( check_t * t_c, const cJSON * t_arr, node_desc_t * t_d ) {

  int           k = 0;
  const cJSON * it;
  cJSON_ArrayForEach( it, t_arr ) {

    char path[64];
    snprintf( path, sizeof path, "/params/%d", k );
    if ( !cJSON_IsObject( it ) ) {

      fail( t_c, path, "parameter must be an object" );
      t_d->params[k].id = "";
    }
    else {

      parseParam( t_c, it, path, &t_d->params[k] );
    }
    k++;
  }
  for ( uint8_t a = 0; a < t_d->paramCount; ++a ) {

    for ( uint8_t b = a + 1; b < t_d->paramCount; ++b ) {

      if ( t_d->params[a].id[0] && 0 == strcmp( t_d->params[a].id, t_d->params[b].id ) ) {

        fail( t_c, "/params", "parameter id \"%s\" is used twice", t_d->params[a].id );
      }
    }
    checkShowIf( t_c, t_d, a );
  }
}

// ---------------------------------------------------------------- resources

// Checks that every {placeholder} of a resource template names a structural parameter (`rebuild: true`), so a live
// parameter change can never alter the resources a node claims.
static bool templateOk( const node_desc_t * t_d, const char * t_s ) {

  if ( !t_s[0] || strlen( t_s ) > kTypeMax ) {

    return false;
  }
  for ( const char * open = strchr( t_s, '{' ); open; open = strchr( open + 1, '{' ) ) {

    const char * close = strchr( open, '}' );
    char         name[kIdMax + 1];
    size_t       n = close ? (size_t)( close - open - 1 ) : 0;
    if ( !close || n < 1 || n > kIdMax ) {

      return false;
    }
    memcpy( name, open + 1, n );
    name[n] = 0;
    int idx = paramIndex( t_d, name );
    if ( idx < 0 || !t_d->params[idx].rebuild ) {

      return false;
    }
  }
  return true;
}

static void checkResources( check_t * t_c, const cJSON * t_j, node_desc_t * t_d ) {

  t_d->resources = jsonGet( t_j, "resources" );
  int           k = 0;
  const cJSON * it;
  cJSON_ArrayForEach( it, t_d->resources ) {

    if ( !cJSON_IsString( it ) || !templateOk( t_d, it->valuestring ) ) {

      char path[64];
      snprintf( path, sizeof path, "/resources/%d", k );
      fail( t_c, path, "resource must be a short name whose {placeholders} name parameters with rebuild: true" );
    }
    k++;
  }
}

// ---------------------------------------------------------------- entry points

static bool allocate( check_t * t_c, const cJSON * t_in, const cJSON * t_out, const cJSON * t_params, node_desc_t * t_d ) {

  int ins = cJSON_GetArraySize( t_in ), outs = cJSON_GetArraySize( t_out ), params = cJSON_GetArraySize( t_params );
  if ( ins + outs > kMaxPortsPerNode ) {

    fail( t_c, "/inputs", "at most %d ports per node", kMaxPortsPerNode );
  }
  if ( params > kMaxParamsPerNode ) {

    fail( t_c, "/params", "at most %d parameters per node", kMaxParamsPerNode );
  }
  if ( !t_c->ok ) {

    return false;
  }
  t_d->inCount    = (uint8_t)ins;
  t_d->outCount   = (uint8_t)outs;
  t_d->paramCount = (uint8_t)params;
  t_d->inputs     = memCalloc( ( (size_t)ins + (size_t)outs + 1 ) * sizeof( port_desc_t ), MEM_BIG );
  t_d->params     = memCalloc( ( (size_t)params + 1 ) * sizeof( param_desc_t ), MEM_BIG );
  t_d->outputs    = t_d->inputs ? t_d->inputs + ins : NULL;
  if ( !t_d->inputs || !t_d->params ) {

    fail( t_c, "", "out of memory" );
    return false;
  }
  return true;
}

static bool checkArrays( check_t * t_c, const cJSON * t_j ) {

  static const char * const kArrays[] = { "inputs", "outputs", "params", "resources" };
  for ( size_t k = 0; k < sizeof kArrays / sizeof kArrays[0]; ++k ) {

    if ( !cJSON_IsArray( jsonGet( t_j, kArrays[k] ) ) ) {

      char path[32];
      snprintf( path, sizeof path, "/%s", kArrays[k] );
      fail( t_c, path, "%s must be a list (may be empty)", kArrays[k] );
    }
  }
  return t_c->ok;
}

bool descriptorParse( const cJSON * t_json, node_desc_t * t_out, problems_t * t_problems ) {

  check_t c = { t_problems, true };
  memset( t_out, 0, sizeof *t_out );
  if ( !cJSON_IsObject( t_json ) ) {

    fail( &c, "", "descriptor must be a JSON object" );
    return false;
  }
  checkHeader( &c, t_json, t_out );
  const cJSON * ins  = jsonGet( t_json, "inputs" );
  const cJSON * outs = jsonGet( t_json, "outputs" );
  if ( !checkArrays( &c, t_json ) || !allocate( &c, ins, outs, jsonGet( t_json, "params" ), t_out ) ) {

    descriptorFree( t_out );
    return false;
  }
  parseParams( &c, jsonGet( t_json, "params" ), t_out );
  parsePorts( &c, ins, "inputs", t_out->inputs );
  parsePorts( &c, outs, "outputs", t_out->outputs );
  linkPortParams( &c, t_out, ins, outs );
  checkUniquePorts( &c, t_out );
  checkGroups( &c, t_out, ins, outs );
  checkResources( &c, t_json, t_out );
  if ( !c.ok ) {

    descriptorFree( t_out );
  }
  return c.ok;
}

void descriptorFree( node_desc_t * t_d ) {

  memFree( t_d->inputs );
  memFree( t_d->params );
  t_d->inputs  = NULL;
  t_d->outputs = NULL;
  t_d->params  = NULL;
}
