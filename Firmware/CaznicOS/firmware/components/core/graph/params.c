// params.c – Parameter values: parse and check JSON against a parameter descriptor, defaults, equality, JSON output.
// Types and rules of PLAN §4.5 ("Parameter types"); the same checks run for native nodes and drivers.
#include "graph/params.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/json.h"

static const char * const kTypeNames[PT_COUNT] = { "num", "bool", "enum", "color", "text", "num_list", "addr", "expr" };

const char * paramTypeName( param_type_t t_type ) { return t_type < PT_COUNT ? kTypeNames[t_type] : "?"; }

bool paramTypeParse( const char * t_name, param_type_t * t_out ) {

  for ( int k = 0; k < PT_COUNT; ++k ) {

    if ( t_name && 0 == strcmp( t_name, kTypeNames[k] ) ) {

      *t_out = (param_type_t)k;
      return true;
    }
  }
  return false;
}

uint16_t paramStrCap( const param_desc_t * t_d ) {

  switch ( t_d->type ) {

    case PT_TEXT:
    case PT_ENUM: return kTextMax + 1;
    case PT_EXPR: return kExprTextMax + 1;
    case PT_ADDR: return 8;
    default:      return 0;
  }
}

static bool why( char * t_buf, size_t t_len, const char * t_msg ) {

  strCopy( t_buf, t_len, t_msg );
  return false;
}

static bool setStr( param_val_t * t_out, const char * t_s ) {

  if ( !t_out->str || strlen( t_s ) >= t_out->strCap ) {

    return false;
  }
  strcpy( t_out->str, t_s );
  return true;
}

static bool checkRange( const param_desc_t * t_d, double t_v, char * t_why, size_t t_len ) {

  if ( !isfinite( t_v ) || fabs( t_v ) > FLT_MAX ) {

    return why( t_why, t_len, "must be a finite number" );  // values are floats: 1e300 would turn into infinity
  }
  if ( ( t_d->hasMin && t_v < t_d->min ) || ( t_d->hasMax && t_v > t_d->max ) ) {

    char msg[64];
    if ( t_d->hasMin && t_d->hasMax ) {

      snprintf( msg, sizeof msg, "must be between %g and %g", (double)t_d->min, (double)t_d->max );
    }
    else {

      snprintf( msg, sizeof msg, t_d->hasMin ? "must be at least %g" : "must be at most %g",
                (double)( t_d->hasMin ? t_d->min : t_d->max ) );
    }
    return why( t_why, t_len, msg );
  }
  return true;
}

static bool parseEnum( const param_desc_t * t_d, const cJSON * t_json, param_val_t * t_out, char * t_why, size_t t_len ) {

  int           index = 0;
  const cJSON * opt;
  cJSON_ArrayForEach( opt, t_d->options ) {

    const cJSON * v = cJSON_GetObjectItemCaseSensitive( opt, "v" );
    if ( cJSON_IsNumber( v ) && cJSON_IsNumber( t_json ) && v->valuedouble == t_json->valuedouble ) {

      t_out->num = (float)v->valuedouble;  // numeric option: str stays ""
      return true;
    }
    if ( cJSON_IsString( v ) && cJSON_IsString( t_json ) && 0 == strcmp( v->valuestring, t_json->valuestring ) ) {

      t_out->num = (float)index;
      return setStr( t_out, v->valuestring );
    }
    index++;
  }
  return why( t_why, t_len, "is not one of the options" );
}

// Accepts "0x3D", "0x3d", the decimal string "61" or the number 61 (the app's parseAddr rules); the value must be one
// of the driver's addresses (options [{v: "0x3D", label}]). Stored canonically as "0x3D".
bool paramAddrParse( const cJSON * t_json, unsigned * t_out ) {

  const char * s = cJSON_IsString( t_json ) ? t_json->valuestring : NULL;
  char *       end = NULL;
  long         v   = -1;
  if ( cJSON_IsNumber( t_json ) && jsonIsInt( t_json ) ) {

    v = t_json->valuedouble >= 0 && t_json->valuedouble <= 0x7F ? (long)t_json->valuedouble : -1;
  }
  else if ( s && ( 0 == strncmp( s, "0x", 2 ) || 0 == strncmp( s, "0X", 2 ) ) ) {

    v = strtol( s + 2, &end, 16 );
    v = ( end == s + 2 || *end ) ? -1 : v;
  }
  else if ( s ) {

    v = strtol( s, &end, 10 );
    v = ( end == s || *end ) ? -1 : v;
  }
  *t_out = (unsigned)v;
  return v >= 0 && v <= 0x7F;
}

static bool parseAddr( const param_desc_t * t_d, const cJSON * t_json, param_val_t * t_out, char * t_why, size_t t_len ) {

  unsigned v = 0;
  if ( !paramAddrParse( t_json, &v ) ) {

    return why( t_why, t_len, "must be an I2C address like \"0x44\"" );
  }
  const cJSON * opt;
  cJSON_ArrayForEach( opt, t_d->options ) {

    unsigned o = 0;
    if ( paramAddrParse( cJSON_GetObjectItemCaseSensitive( opt, "v" ), &o ) && o == v ) {

      char canon[8];
      snprintf( canon, sizeof canon, "0x%02X", v );
      t_out->num = (float)v;
      return setStr( t_out, canon );
    }
  }
  return why( t_why, t_len, "is not one of the device's addresses" );
}

static bool parseList( const param_desc_t * t_d, const cJSON * t_json, param_val_t * t_out, char * t_why, size_t t_len ) {

  int n = cJSON_GetArraySize( t_json );
  if ( !cJSON_IsArray( t_json ) || n < 1 || n > kNumListMax ) {

    return why( t_why, t_len, "must be a list of 1 to 8 numbers" );
  }
  t_out->listLen = 0;
  const cJSON * it;
  cJSON_ArrayForEach( it, t_json ) {

    if ( !cJSON_IsNumber( it ) || !checkRange( t_d, it->valuedouble, t_why, t_len ) ) {

      return cJSON_IsNumber( it ) ? false : why( t_why, t_len, "must be a list of numbers" );
    }
    t_out->list[t_out->listLen++] = (float)it->valuedouble;
  }
  t_out->num = t_out->list[0];
  return true;
}

static bool parseText( const param_desc_t * t_d, const cJSON * t_json, param_val_t * t_out, char * t_why, size_t t_len ) {

  if ( !cJSON_IsString( t_json ) ) {

    return why( t_why, t_len, "must be a string" );
  }
  size_t max = t_d->maxLen ? t_d->maxLen : ( PT_EXPR == t_d->type ? kExprTextMax : kTextMax );
  char   internal[kExprTextMax + 2];
  size_t n = valueTextFromUtf8( t_json->valuestring, internal, sizeof internal );
  if ( n > max || n >= t_out->strCap ) {

    char msg[48];
    snprintf( msg, sizeof msg, "must be at most %u characters", (unsigned)max );
    return why( t_why, t_len, msg );
  }
  return setStr( t_out, internal );
}

bool paramParse( const param_desc_t * t_d, const cJSON * t_json, param_val_t * t_out, char * t_why, size_t t_whyLen ) {

  if ( t_out->str ) {

    t_out->str[0] = 0;
  }
  t_out->num     = 0;
  t_out->listLen = 0;
  switch ( t_d->type ) {

    case PT_NUM:
      if ( !cJSON_IsNumber( t_json ) ) return why( t_why, t_whyLen, "must be a number" );
      if ( !checkRange( t_d, t_json->valuedouble, t_why, t_whyLen ) ) return false;
      t_out->num = (float)t_json->valuedouble;
      return true;
    case PT_BOOL:
      if ( !cJSON_IsBool( t_json ) ) return why( t_why, t_whyLen, "must be true or false" );
      t_out->num = cJSON_IsTrue( t_json ) ? 1.0f : 0.0f;
      return true;
    case PT_COLOR: {

      uint32_t c;
      if ( !cJSON_IsString( t_json ) || !valueColorParse( t_json->valuestring, &c ) ) {

        return why( t_why, t_whyLen, "must be a color like \"#FF5A00\"" );
      }
      t_out->num = (float)c;
      return true;
    }
    case PT_ENUM:     return parseEnum( t_d, t_json, t_out, t_why, t_whyLen );
    case PT_ADDR:     return parseAddr( t_d, t_json, t_out, t_why, t_whyLen );
    case PT_NUM_LIST: return parseList( t_d, t_json, t_out, t_why, t_whyLen );
    default:          return parseText( t_d, t_json, t_out, t_why, t_whyLen );  // PT_TEXT, PT_EXPR
  }
}

// The natural default of a type when the descriptor names none.
static cJSON * naturalDefault( const param_desc_t * t_d ) {

  switch ( t_d->type ) {

    case PT_NUM:   return cJSON_CreateNumber( t_d->hasMin && t_d->min > 0 ? t_d->min : 0 );
    case PT_BOOL:  return cJSON_CreateFalse();
    case PT_COLOR: return cJSON_CreateString( "#000000" );
    case PT_NUM_LIST: {

      double zero = 0;
      return cJSON_CreateDoubleArray( &zero, 1 );
    }
    case PT_ENUM: {

      const cJSON * first = cJSON_GetArrayItem( t_d->options, 0 );
      return cJSON_Duplicate( cJSON_GetObjectItemCaseSensitive( first, "v" ), true );
    }
    case PT_ADDR: {

      const cJSON * first = cJSON_GetArrayItem( t_d->options, 0 );
      return cJSON_Duplicate( cJSON_GetObjectItemCaseSensitive( first, "v" ), true );
    }
    default:      return cJSON_CreateString( "" );
  }
}

bool paramDefault( const param_desc_t * t_d, param_val_t * t_out ) {

  char          reason[64];
  const cJSON * def = cJSON_GetObjectItemCaseSensitive( t_d->json, "default" );
  if ( def ) {

    return paramParse( t_d, def, t_out, reason, sizeof reason );
  }
  cJSON * natural = naturalDefault( t_d );
  bool    ok      = natural && paramParse( t_d, natural, t_out, reason, sizeof reason );
  cJSON_Delete( natural );
  return ok;
}

bool paramFromConfig( const param_desc_t * t_d, const cJSON * t_params, param_val_t * t_out, char * t_why, size_t t_whyLen ) {

  const cJSON * v = cJSON_GetObjectItemCaseSensitive( t_params, t_d->id );
  if ( !v ) {

    if ( !paramDefault( t_d, t_out ) ) {

      return why( t_why, t_whyLen, "has an invalid default" );
    }
    return true;
  }
  return paramParse( t_d, v, t_out, t_why, t_whyLen );
}

bool paramEqual( const param_desc_t * t_d, const param_val_t * t_a, const param_val_t * t_b ) {

  if ( PT_NUM_LIST == t_d->type ) {

    return t_a->listLen == t_b->listLen && 0 == memcmp( t_a->list, t_b->list, t_a->listLen * sizeof( float ) );
  }
  if ( paramStrCap( t_d ) && t_a->str && t_b->str && 0 != strcmp( t_a->str, t_b->str ) ) {

    return false;
  }
  return t_a->num == t_b->num;
}

void paramCopy( param_val_t * t_dst, const param_val_t * t_src ) {

  char *   str = t_dst->str;
  uint16_t cap = t_dst->strCap;
  *t_dst       = *t_src;
  t_dst->str   = str;
  t_dst->strCap = cap;
  if ( str && cap ) {

    strCopy( str, cap, t_src->str ? t_src->str : "" );
  }
}

cJSON * paramToJson( const param_desc_t * t_d, const param_val_t * t_v ) {

  switch ( t_d->type ) {

    case PT_NUM:  return jsonFloat( t_v->num );
    case PT_BOOL: return cJSON_CreateBool( 0.0f != t_v->num );
    case PT_COLOR: {

      char hex[8];
      valueColorFormat( (uint32_t)t_v->num, hex );
      return cJSON_CreateString( hex );
    }
    case PT_ENUM:
      return t_v->str && t_v->str[0] ? cJSON_CreateString( t_v->str ) : jsonFloat( t_v->num );
    case PT_NUM_LIST: {

      cJSON * a = cJSON_CreateArray();
      for ( uint8_t k = 0; k < t_v->listLen; ++k ) {

        cJSON_AddItemToArray( a, jsonFloat( t_v->list[k] ) );
      }
      return a;
    }
    default: {  // text, expr, addr

      char utf8[kExprTextMax * 2 + 1];
      valueTextToUtf8( t_v->str ? t_v->str : "", utf8, sizeof utf8 );
      return cJSON_CreateString( utf8 );
    }
  }
}

value_t paramAsValue( const param_val_t * t_v, val_type_t t_type ) {

  switch ( t_type ) {

    case VAL_NUM:   return valueNum( t_v->num );
    case VAL_BOOL:  return valueBool( 0.0f != t_v->num );
    case VAL_COLOR: return valueColor( (uint32_t)t_v->num );
    default:        return valueText( t_v->str ? t_v->str : "" );
  }
}

bool paramFitsPort( const param_desc_t * t_d, val_type_t t_port ) {

  switch ( t_port ) {

    case VAL_NUM:   return PT_NUM == t_d->type;
    case VAL_BOOL:  return PT_BOOL == t_d->type;
    case VAL_COLOR: return PT_COLOR == t_d->type;
    default:        return PT_TEXT == t_d->type;
  }
}

void paramSetInit( param_set_t * t_set, const node_desc_t * t_d ) {

  memset( t_set->v, 0, sizeof t_set->v );
  for ( uint8_t k = 0; k < t_d->paramCount && k < kMaxParamsPerNode; ++k ) {

    t_set->v[k].strCap = paramStrCap( &t_d->params[k] );
    t_set->v[k].str    = t_set->v[k].strCap ? t_set->str[k] : NULL;
  }
}

static bool resolveInput( void * t_ctx, const char * t_name, size_t t_len, expr_sym_t * t_sym ) {

  const node_desc_t * d = t_ctx;
  for ( uint8_t k = 0; k < d->inCount; ++k ) {

    const port_desc_t * p = &d->inputs[k];
    if ( ( VAL_NUM == p->type || VAL_BOOL == p->type ) && strlen( p->id ) == t_len && 0 == strncmp( p->id, t_name, t_len ) ) {

      t_sym->kind  = EXPR_SYM_NUM;
      t_sym->index = k;
      return true;
    }
  }
  return false;
}

err_t paramCheckExpr( const node_desc_t * t_d, const char * t_src, uint8_t * t_code, size_t t_cap, size_t * t_used,
                      expr_error_t * t_err ) {

  return exprCompile( t_src, strlen( t_src ), resolveInput, (void *)t_d, t_code, t_cap, t_used, t_err );
}
