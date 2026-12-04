// hexbytes.c – Hex byte strings ("66 66 93", "??" wildcards) and the tokenizer of driver byte templates.
// A byte template is hex bytes mixed with {expr} or {expr:u16be} insertions (PLAN §5.3.1).
#include "base/hexbytes.h"

#include <ctype.h>
#include <string.h>

int hexDigit( char t_c ) {

  if ( t_c >= '0' && t_c <= '9' ) return t_c - '0';
  if ( t_c >= 'a' && t_c <= 'f' ) return t_c - 'a' + 10;
  if ( t_c >= 'A' && t_c <= 'F' ) return t_c - 'A' + 10;
  return -1;
}

bool hexParse( const char * t_s, uint8_t * t_out, uint8_t * t_mask, size_t t_max, size_t * t_n ) {

  size_t n = 0;
  const char * s = t_s;
  while ( *s ) {

    if ( ' ' == *s || '\t' == *s ) {

      s++;
      continue;
    }
    if ( n >= t_max || !s[1] ) {

      return false;
    }
    if ( '?' == s[0] && '?' == s[1] && t_mask ) {

      t_out[n]  = 0;
      t_mask[n] = 0;
    }
    else {

      int hi = hexDigit( s[0] ), lo = hexDigit( s[1] );
      if ( hi < 0 || lo < 0 ) {

        return false;
      }
      t_out[n] = (uint8_t)( hi << 4 | lo );
      if ( t_mask ) {

        t_mask[n] = 0xFF;
      }
    }
    n++;
    s += 2;
  }
  *t_n = n;
  return true;
}

size_t hexFormat( const uint8_t * t_b, size_t t_n, char * t_out, size_t t_size ) {

  static const char kDigits[] = "0123456789ABCDEF";
  size_t o = 0;
  for ( size_t k = 0; k < t_n && o + 3 < t_size; ++k ) {

    if ( k ) {

      t_out[o++] = ' ';
    }
    t_out[o++] = kDigits[t_b[k] >> 4];
    t_out[o++] = kDigits[t_b[k] & 15];
  }
  if ( t_size ) {

    t_out[o] = 0;
  }
  return o;
}

static const struct {
  const char * name;
  hex_enc_t    enc;
} kEncodings[] = {
  { "u8", HEX_ENC_U8 },       { "u16be", HEX_ENC_U16BE }, { "u16le", HEX_ENC_U16LE },
  { "u32be", HEX_ENC_U32BE }, { "u32le", HEX_ENC_U32LE },
};

// Splits "expr:enc" at the last colon if what follows is an encoding name; a ternary's colon is kept.
static void splitEncoding( hex_seg_t * t_seg ) {

  t_seg->enc = HEX_ENC_U8;
  const char * colon = NULL;
  for ( size_t k = 0; k < t_seg->exprLen; ++k ) {

    if ( ':' == t_seg->expr[k] ) {

      colon = t_seg->expr + k;
    }
  }
  if ( !colon ) {

    return;
  }
  const char * name = colon + 1;
  size_t       len  = (size_t)( t_seg->expr + t_seg->exprLen - name );
  while ( len && isspace( (unsigned char)*name ) ) { name++; len--; }
  while ( len && isspace( (unsigned char)name[len - 1] ) ) { len--; }
  for ( size_t k = 0; k < sizeof kEncodings / sizeof kEncodings[0]; ++k ) {

    if ( strlen( kEncodings[k].name ) == len && 0 == strncmp( kEncodings[k].name, name, len ) ) {

      t_seg->enc     = (uint8_t)kEncodings[k].enc;
      t_seg->exprLen = (size_t)( colon - t_seg->expr );
      return;
    }
  }
}

static int readExpr( const char ** t_cursor, const char * t_start, hex_seg_t * t_seg, const char ** t_err ) {

  const char * s     = *t_cursor + 1;
  const char * close = strchr( s, '}' );
  if ( !close ) {

    *t_err = "missing '}'";
    return -1;
  }
  t_seg->kind    = HEX_SEG_EXPR;
  t_seg->expr    = s;
  t_seg->exprLen = (size_t)( close - s );
  t_seg->col     = (uint16_t)( s - t_start + 1 );
  const char * a = s, * z = close;
  while ( a < z && isspace( (unsigned char)*a ) ) a++;
  while ( z > a && isspace( (unsigned char)z[-1] ) ) z--;
  if ( 10 == z - a && 0 == strncmp( a, "crc:modbus", 10 ) ) {

    t_seg->kind = HEX_SEG_CRC_MODBUS;
    t_seg->enc  = HEX_ENC_U16LE;
    *t_cursor   = close + 1;
    return 1;
  }
  splitEncoding( t_seg );
  if ( 0 == t_seg->exprLen ) {

    *t_err = "empty expression";
    return -1;
  }
  *t_cursor = close + 1;
  return 1;
}

int hexTemplateNext( const char ** t_cursor, const char * t_start, hex_seg_t * t_seg, const char ** t_err ) {

  const char * s = *t_cursor;
  while ( ' ' == *s || '\t' == *s ) {

    s++;
  }
  memset( t_seg, 0, sizeof *t_seg );
  t_seg->col = (uint16_t)( s - t_start + 1 );
  *t_cursor  = s;
  if ( !*s ) {

    return 0;
  }
  if ( '{' == *s ) {

    return readExpr( t_cursor, t_start, t_seg, t_err );
  }
  int hi = hexDigit( s[0] ), lo = s[1] ? hexDigit( s[1] ) : -1;
  if ( hi < 0 || lo < 0 ) {

    *t_err = "expected two hex digits or '{'";
    return -1;
  }
  t_seg->kind = HEX_SEG_BYTE;
  t_seg->byte = (uint8_t)( hi << 4 | lo );
  *t_cursor   = s + 2;
  return 1;
}

uint8_t hexEncWidth( hex_enc_t t_enc ) {

  switch ( t_enc ) {

    case HEX_ENC_U16BE:
    case HEX_ENC_U16LE: return 2;
    case HEX_ENC_U32BE:
    case HEX_ENC_U32LE: return 4;
    default:            return 1;
  }
}

uint16_t hexCrcModbus( const uint8_t * t_b, size_t t_n ) {

  uint16_t crc = 0xFFFF;
  for ( size_t k = 0; k < t_n; ++k ) {

    crc ^= t_b[k];
    for ( int bit = 0; bit < 8; ++bit ) {

      crc = ( crc & 1 ) ? (uint16_t)( ( crc >> 1 ) ^ 0xA001 ) : (uint16_t)( crc >> 1 );
    }
  }
  return crc;
}

uint8_t hexEncode( hex_enc_t t_enc, uint32_t t_v, uint8_t * t_out ) {

  uint8_t n = hexEncWidth( t_enc );
  bool    be = HEX_ENC_U16BE == t_enc || HEX_ENC_U32BE == t_enc;
  for ( uint8_t k = 0; k < n; ++k ) {

    uint8_t shift = (uint8_t)( 8 * ( be ? n - 1 - k : k ) );
    t_out[k]      = (uint8_t)( t_v >> shift );
  }
  return n;
}
