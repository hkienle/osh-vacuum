// json.c – Thin cJSON helpers (typed getters, value conversion) and a bounded string builder for hot paths.
// cJSON allocates through memAlloc(MEM_BIG) once jsonInit() ran, so all JSON trees live in PSRAM on the device.
#include "base/json.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/mem.h"

static void * hookAlloc( size_t t_size ) { return memAlloc( t_size, MEM_BIG ); }

static void hookFree( void * t_ptr ) { memFree( t_ptr ); }

void jsonInit( void ) {

  cJSON_Hooks hooks = { .malloc_fn = hookAlloc, .free_fn = hookFree };
  cJSON_InitHooks( &hooks );
}

// True if every number in the tree is finite. cJSON reads 1e999 as infinity; no message may carry one. The recursion is
// bounded by CJSON_NESTING_LIMIT (16).
static bool allFinite( const cJSON * t_item ) {

  for ( ; t_item; t_item = t_item->next ) {

    if ( ( cJSON_IsNumber( t_item ) && !isfinite( t_item->valuedouble ) ) || !allFinite( t_item->child ) ) {

      return false;
    }
  }
  return true;
}

cJSON * jsonParse( const char * t_text, size_t t_len ) {

  cJSON * root = t_text ? cJSON_ParseWithLength( t_text, t_len ) : NULL;
  if ( root && !allFinite( root ) ) {

    cJSON_Delete( root );
    return NULL;
  }
  return root;
}

char * jsonPrint( const cJSON * t_item ) { return cJSON_PrintUnformatted( t_item ); }

double jsonNum( const cJSON * t_obj, const char * t_key, double t_def ) {

  double v;
  return jsonGetNum( t_obj, t_key, &v ) ? v : t_def;
}

const char * jsonStr( const cJSON * t_obj, const char * t_key, const char * t_def ) {

  const char * v;
  return jsonGetStr( t_obj, t_key, &v ) ? v : t_def;
}

bool jsonBool( const cJSON * t_obj, const char * t_key, bool t_def ) {

  bool v;
  return jsonGetBool( t_obj, t_key, &v ) ? v : t_def;
}

bool jsonGetNum( const cJSON * t_obj, const char * t_key, double * t_out ) {

  const cJSON * it = cJSON_GetObjectItemCaseSensitive( t_obj, t_key );
  if ( !cJSON_IsNumber( it ) ) {

    return false;
  }
  *t_out = it->valuedouble;
  return true;
}

bool jsonGetStr( const cJSON * t_obj, const char * t_key, const char ** t_out ) {

  const cJSON * it = cJSON_GetObjectItemCaseSensitive( t_obj, t_key );
  if ( !cJSON_IsString( it ) ) {

    return false;
  }
  *t_out = it->valuestring;
  return true;
}

bool jsonGetBool( const cJSON * t_obj, const char * t_key, bool * t_out ) {

  const cJSON * it = cJSON_GetObjectItemCaseSensitive( t_obj, t_key );
  if ( !cJSON_IsBool( it ) ) {

    return false;
  }
  *t_out = cJSON_IsTrue( it );
  return true;
}

bool jsonIsInt( const cJSON * t_item ) {

  return cJSON_IsNumber( t_item ) && isfinite( t_item->valuedouble ) && floor( t_item->valuedouble ) == t_item->valuedouble;
}

// Shortest decimal text that reads back as the same float (at most 9 significant digits are ever needed).
static void shortestFloat( float t_v, char t_buf[32] ) {

  for ( int digits = 6; digits <= 9; ++digits ) {

    snprintf( t_buf, 32, "%.*g", digits, (double)t_v );
    if ( strtof( t_buf, NULL ) == t_v ) {

      return;
    }
  }
}

const cJSON * jsonGet( const cJSON * t_obj, const char * t_key ) { return cJSON_GetObjectItemCaseSensitive( t_obj, t_key ); }

cJSON * jsonFloat( float t_v ) {

  if ( !isfinite( t_v ) ) {

    return cJSON_CreateNull();
  }
  char buf[32];
  shortestFloat( t_v, buf );
  return cJSON_CreateNumber( strtod( buf, NULL ) );
}

cJSON * jsonAddFloat( cJSON * t_obj, const char * t_key, float t_v ) {

  cJSON * it = jsonFloat( t_v );
  return jsonAdd( t_obj, t_key, it ) ? it : NULL;
}

bool jsonAdd( cJSON * t_obj, const char * t_key, cJSON * t_item ) {

  if ( t_obj && t_item && cJSON_AddItemToObject( t_obj, t_key, t_item ) ) {

    return true;
  }
  cJSON_Delete( t_item );
  return false;
}

bool jsonPush( cJSON * t_arr, cJSON * t_item ) {

  if ( t_arr && t_item && cJSON_AddItemToArray( t_arr, t_item ) ) {

    return true;
  }
  cJSON_Delete( t_item );
  return false;
}

cJSON * jsonFromValue( const value_t * t_v ) {

  if ( !t_v->valid ) {

    return cJSON_CreateNull();
  }
  switch ( t_v->type ) {

    case VAL_NUM:  return jsonFloat( t_v->num );
    case VAL_BOOL: return cJSON_CreateBool( t_v->b );
    case VAL_COLOR: {

      char hex[8];
      valueColorFormat( t_v->color, hex );
      return cJSON_CreateString( hex );
    }
    default: {

      char utf8[kTextMax * 2 + 1];
      valueTextToUtf8( t_v->text, utf8, sizeof utf8 );
      return cJSON_CreateString( utf8 );
    }
  }
}

bool jsonToValue( const cJSON * t_item, val_type_t t_type, value_t * t_out, char * t_textBuf ) {

  if ( cJSON_IsNull( t_item ) ) {

    *t_out = valueInvalid( t_type );
    return true;
  }
  switch ( t_type ) {

    case VAL_NUM:
      if ( cJSON_IsBool( t_item ) ) {

        *t_out = valueNum( cJSON_IsTrue( t_item ) ? 1.0f : 0.0f );
        return true;
      }
      if ( !cJSON_IsNumber( t_item ) ) return false;
      *t_out = valueNum( (float)t_item->valuedouble );
      return true;
    case VAL_BOOL:
      if ( cJSON_IsNumber( t_item ) ) {

        *t_out = valueBool( t_item->valuedouble >= 0.5 );
        return true;
      }
      if ( !cJSON_IsBool( t_item ) ) return false;
      *t_out = valueBool( cJSON_IsTrue( t_item ) );
      return true;
    case VAL_COLOR: {

      uint32_t c;
      if ( !cJSON_IsString( t_item ) || !valueColorParse( t_item->valuestring, &c ) ) return false;
      *t_out = valueColor( c );
      return true;
    }
    default:
      if ( !cJSON_IsString( t_item ) ) return false;
      valueTextFromUtf8( t_item->valuestring, t_textBuf, kTextMax + 1 );
      *t_out = valueText( t_textBuf );
      return true;
  }
}

static void addIfSet( cJSON * t_obj, const char * t_key, const char * t_value ) {

  if ( t_value[0] ) {

    cJSON_AddStringToObject( t_obj, t_key, t_value );
  }
}

cJSON * jsonFromProblems( const problems_t * t_list ) {

  cJSON * out = cJSON_CreateArray();
  for ( uint16_t k = 0; k < t_list->count; ++k ) {

    const problem_t * p    = &t_list->items[k];
    cJSON *           item = cJSON_CreateObject();
    cJSON_AddStringToObject( item, "rule", p->rule );
    cJSON_AddStringToObject( item, "severity", SEV_WARNING == p->severity ? "warning" : "error" );
    addIfSet( item, "node", p->node );
    addIfSet( item, "port", p->port );
    addIfSet( item, "param", p->param );
    addIfSet( item, "path", p->path );
    if ( p->col > 0 ) {

      cJSON_AddNumberToObject( item, "col", p->col );
    }
    cJSON_AddStringToObject( item, "msg", p->msg );
    cJSON_AddItemToArray( out, item );
  }
  return out;
}

// ---------------------------------------------------------------- jbuf

void jbufInit( jbuf_t * t_b, char * t_buf, size_t t_cap ) {

  t_b->buf      = t_buf;
  t_b->cap      = t_cap;
  t_b->len      = 0;
  t_b->overflow = false;
  if ( t_cap ) {

    t_buf[0] = 0;
  }
}

static void jbufAppend( jbuf_t * t_b, const char * t_s, size_t t_n ) {

  if ( t_b->len + t_n + 1 > t_b->cap ) {

    t_b->overflow = true;
    return;
  }
  memcpy( t_b->buf + t_b->len, t_s, t_n );
  t_b->len += t_n;
  t_b->buf[t_b->len] = 0;
}

void jbufRaw( jbuf_t * t_b, const char * t_s ) { jbufAppend( t_b, t_s, strlen( t_s ) ); }

void jbufPrintf( jbuf_t * t_b, const char * t_fmt, ... ) {

  char    tmp[256];
  va_list ap;
  va_start( ap, t_fmt );
  int n = vsnprintf( tmp, sizeof tmp, t_fmt, ap );
  va_end( ap );
  if ( n < 0 || (size_t)n >= sizeof tmp ) {

    t_b->overflow = true;
    return;
  }
  jbufAppend( t_b, tmp, (size_t)n );
}

void jbufString( jbuf_t * t_b, const char * t_s ) {

  jbufAppend( t_b, "\"", 1 );
  for ( const unsigned char * s = (const unsigned char *)t_s; *s; ++s ) {

    char esc[8];
    if ( '"' == *s || '\\' == *s ) {

      esc[0] = '\\';
      esc[1] = (char)*s;
      jbufAppend( t_b, esc, 2 );
    }
    else if ( *s < 0x20 ) {

      snprintf( esc, sizeof esc, "\\u%04x", *s );
      jbufAppend( t_b, esc, 6 );
    }
    else {

      jbufAppend( t_b, (const char *)s, 1 );
    }
  }
  jbufAppend( t_b, "\"", 1 );
}

void jbufFloat( jbuf_t * t_b, float t_v ) {

  if ( !isfinite( t_v ) ) {

    jbufRaw( t_b, "null" );
    return;
  }
  char buf[32];
  shortestFloat( t_v, buf );
  jbufRaw( t_b, buf );
}

void jbufValue( jbuf_t * t_b, const value_t * t_v ) {

  if ( !t_v->valid ) {

    jbufRaw( t_b, "null" );
    return;
  }
  switch ( t_v->type ) {

    case VAL_NUM:  jbufFloat( t_b, t_v->num ); break;
    case VAL_BOOL: jbufRaw( t_b, t_v->b ? "true" : "false" ); break;
    case VAL_COLOR: {

      char hex[8];
      valueColorFormat( t_v->color, hex );
      jbufString( t_b, hex );
      break;
    }
    default: {

      char utf8[kTextMax * 2 + 1];
      valueTextToUtf8( t_v->text, utf8, sizeof utf8 );
      jbufString( t_b, utf8 );
      break;
    }
  }
}
