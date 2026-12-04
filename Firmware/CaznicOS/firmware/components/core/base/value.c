// value.c – Port value type (num, bool, color, text) with a valid flag, and the implicit link conversions.
// Conversion rules are those of PLAN §4.1; text values are ASCII with one extension, the degree sign (kTextDegree).
#include "base/value.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "base/hexbytes.h"

static const char * const kTypeNames[VAL_TYPE_COUNT] = { "num", "bool", "color", "text" };

value_t valueNum( float t_v ) {

  value_t v = { .type = VAL_NUM, .valid = !isnan( t_v ), .num = t_v };
  return v;
}

value_t valueBool( bool t_v ) {

  value_t v = { .type = VAL_BOOL, .valid = true, .b = t_v };
  return v;
}

value_t valueColor( uint32_t t_rgb ) {

  value_t v = { .type = VAL_COLOR, .valid = true, .color = t_rgb & 0xFFFFFFu };
  return v;
}

value_t valueText( const char * t_s ) {

  value_t v = { .type = VAL_TEXT, .valid = NULL != t_s, .text = t_s ? t_s : "" };
  return v;
}

value_t valueInvalid( val_type_t t_type ) {

  value_t v = { .type = (uint8_t)t_type, .valid = false, .color = 0 };
  if ( VAL_TEXT == t_type ) {

    v.text = "";
  }
  return v;
}

const char * valueTypeName( val_type_t t_type ) { return t_type < VAL_TYPE_COUNT ? kTypeNames[t_type] : "?"; }

bool valueTypeParse( const char * t_name, val_type_t * t_out ) {

  for ( int k = 0; k < VAL_TYPE_COUNT; ++k ) {

    if ( t_name && 0 == strcmp( t_name, kTypeNames[k] ) ) {

      *t_out = (val_type_t)k;
      return true;
    }
  }
  return false;
}

bool valueConvertible( val_type_t t_from, val_type_t t_to ) {

  if ( t_from == t_to ) {

    return true;
  }
  switch ( t_to ) {

    case VAL_NUM:  return VAL_BOOL == t_from;
    case VAL_BOOL: return VAL_NUM == t_from;
    case VAL_TEXT: return VAL_NUM == t_from || VAL_BOOL == t_from;
    default:       return false;
  }
}

void valueFormatNum( float t_v, uint8_t t_decimals, const char * t_unit, char * t_buf, size_t t_size ) {

  char num[24];
  if ( t_decimals > 6 ) {

    t_decimals = 6;
  }
  if ( isnan( t_v ) ) {

    strcpy( num, "--" );
  }
  else {

    float r = t_v;
    snprintf( num, sizeof num, "%.*f", t_decimals, (double)r );
    if ( 0 == strcmp( num, "-0" ) || ( num[0] == '-' && strspn( num + 1, "0." ) == strlen( num + 1 ) ) ) {

      memmove( num, num + 1, strlen( num ) );  // no "-0.0"
    }
  }
  if ( t_unit && t_unit[0] ) {

    char unit[16];
    valueTextFromUtf8( t_unit, unit, sizeof unit );
    snprintf( t_buf, t_size, "%s %s", num, unit );
  }
  else {

    snprintf( t_buf, t_size, "%s", num );
  }
}

static value_t convertToText( const value_t * t_src, const value_fmt_t * t_fmt, char * t_buf ) {

  if ( !t_src->valid ) {

    strcpy( t_buf, "--" );
  }
  else if ( VAL_BOOL == t_src->type ) {

    strcpy( t_buf, t_src->b ? "ON" : "OFF" );
  }
  else {

    valueFormatNum( t_src->num, t_fmt ? t_fmt->decimals : 0, t_fmt ? t_fmt->unit : NULL, t_buf, kTextMax + 1 );
  }
  return valueText( t_buf );
}

value_t valueConvert( const value_t * t_src, val_type_t t_to, const value_fmt_t * t_fmt, char * t_buf ) {

  if ( t_src->type == t_to ) {

    return *t_src;
  }
  if ( VAL_TEXT == t_to ) {

    return convertToText( t_src, t_fmt, t_buf );
  }
  value_t out = valueInvalid( t_to );
  if ( !t_src->valid || !valueConvertible( (val_type_t)t_src->type, t_to ) ) {

    return out;
  }
  if ( VAL_NUM == t_to ) {

    out = valueNum( t_src->b ? 1.0f : 0.0f );
  }
  else if ( VAL_BOOL == t_to ) {

    out = valueBool( t_src->num >= 0.5f );
  }
  return out;
}

bool valueColorParse( const char * t_s, uint32_t * t_out ) {

  if ( !t_s || '#' != t_s[0] || 7 != strlen( t_s ) ) {

    return false;
  }
  uint32_t v = 0;
  for ( int k = 1; k < 7; ++k ) {

    int d = hexDigit( t_s[k] );
    if ( d < 0 ) {

      return false;
    }
    v = ( v << 4 ) | (uint32_t)d;
  }
  *t_out = v;
  return true;
}

void valueColorFormat( uint32_t t_rgb, char t_buf[8] ) { snprintf( t_buf, 8, "#%06X", (unsigned)( t_rgb & 0xFFFFFFu ) ); }

bool valueEqual( const value_t * t_a, const value_t * t_b ) {

  if ( t_a->type != t_b->type || t_a->valid != t_b->valid ) {

    return false;
  }
  if ( !t_a->valid ) {

    return true;
  }
  switch ( t_a->type ) {

    case VAL_NUM:   return t_a->num == t_b->num;
    case VAL_BOOL:  return t_a->b == t_b->b;
    case VAL_COLOR: return t_a->color == t_b->color;
    default:        return 0 == strcmp( t_a->text, t_b->text );
  }
}

size_t valueTextFromUtf8( const char * t_in, char * t_out, size_t t_size ) {

  size_t n = 0;
  const unsigned char * s = (const unsigned char *)( t_in ? t_in : "" );
  while ( *s && n + 1 < t_size ) {

    unsigned char c = *s;
    if ( 0xC2 == c && 0xB0 == s[1] ) {  // U+00B0 degree sign

      t_out[n++] = (char)kTextDegree;
      s += 2;
      continue;
    }
    if ( 0xC2 == c && 0xB5 == s[1] ) {  // U+00B5 micro sign

      t_out[n++] = 'u';
      s += 2;
      continue;
    }
    if ( 0xCE == c && 0xBC == s[1] ) {  // U+03BC greek mu

      t_out[n++] = 'u';
      s += 2;
      continue;
    }
    if ( c >= 0x80 ) {  // skip the rest of an unknown multi-byte sequence

      s++;
      while ( ( *s & 0xC0 ) == 0x80 ) {

        s++;
      }
      t_out[n++] = '?';
      continue;
    }
    t_out[n++] = ( c < 0x20 || c == kTextDegree ) ? '?' : (char)c;
    s++;
  }
  if ( t_size ) {

    t_out[n] = 0;
  }
  return n;
}

size_t valueTextToUtf8( const char * t_in, char * t_out, size_t t_size ) {

  size_t n = 0;
  for ( const char * s = t_in ? t_in : ""; *s; ++s ) {

    if ( kTextDegree == (unsigned char)*s ) {

      if ( n + 3 > t_size ) {

        break;
      }
      t_out[n++] = (char)0xC2;
      t_out[n++] = (char)0xB0;
      continue;
    }
    if ( n + 2 > t_size ) {

      break;
    }
    t_out[n++] = *s;
  }
  if ( t_size ) {

    t_out[n] = 0;
  }
  return n;
}

int valueListItem( const char * t_list, int t_k, int t_max, char * t_out, size_t t_size ) {

  int count = 0;
  if ( t_size ) {

    t_out[0] = '\0';
  }
  for ( const char * p = t_list ? t_list : ""; *p && count < t_max; ++count ) {

    const char * end = strchr( p, ',' );
    size_t       len = end ? (size_t)( end - p ) : strlen( p );
    const char * a   = p;
    while ( len && ' ' == *a ) {

      a++;
      len--;
    }
    while ( len && ' ' == a[len - 1] ) {

      len--;
    }
    if ( count == t_k && t_size ) {

      snprintf( t_out, t_size, "%.*s", (int)len, a );
    }
    p = end ? end + 1 : p + strlen( p );
  }
  return count;
}
