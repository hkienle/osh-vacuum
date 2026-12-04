// codec.c – CRC-32 (IEEE 802.3, as used by zlib and the app) and Base64 for chunked transfers (PLAN §6.3).
// Bitwise CRC (no table) keeps the flash footprint small; transfers are a few kB per second at most.
#include "base/codec.h"

#include <stdio.h>
#include <string.h>

#include "base/hexbytes.h"

static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

uint32_t codecCrc32( uint32_t t_crc, const void * t_data, size_t t_n ) {

  const uint8_t * p   = t_data;
  uint32_t        crc = ~t_crc;
  while ( t_n-- ) {

    crc ^= *p++;
    for ( int k = 0; k < 8; ++k ) {

      crc = ( crc >> 1 ) ^ ( 0xEDB88320u & ( 0u - ( crc & 1u ) ) );
    }
  }
  return ~crc;
}

void codecCrc32Hex( uint32_t t_crc, char t_out[9] ) { snprintf( t_out, 9, "%08x", (unsigned)t_crc ); }

bool codecHexU32( const char * t_s, uint32_t * t_out ) {

  size_t n = t_s ? strlen( t_s ) : 0;
  if ( n < 1 || n > 8 ) {

    return false;
  }
  uint32_t v = 0;
  for ( size_t k = 0; k < n; ++k ) {

    int d = hexDigit( t_s[k] );
    if ( d < 0 ) {

      return false;
    }
    v = ( v << 4 ) | (uint32_t)d;
  }
  *t_out = v;
  return true;
}

size_t codecBase64Len( size_t t_n ) { return ( t_n + 2 ) / 3 * 4; }

size_t codecBase64Encode( const uint8_t * t_in, size_t t_n, char * t_out ) {

  size_t o = 0;
  for ( size_t i = 0; i < t_n; i += 3 ) {

    uint32_t v = (uint32_t)t_in[i] << 16;
    if ( i + 1 < t_n ) v |= (uint32_t)t_in[i + 1] << 8;
    if ( i + 2 < t_n ) v |= t_in[i + 2];
    t_out[o++] = kB64[( v >> 18 ) & 63];
    t_out[o++] = kB64[( v >> 12 ) & 63];
    t_out[o++] = i + 1 < t_n ? kB64[( v >> 6 ) & 63] : '=';
    t_out[o++] = i + 2 < t_n ? kB64[v & 63] : '=';
  }
  t_out[o] = 0;
  return o;
}

static int b64Index( char t_c ) {

  const char * p = t_c ? strchr( kB64, t_c ) : NULL;
  return p ? (int)( p - kB64 ) : -1;
}

bool codecBase64Decode( const char * t_in, size_t t_len, uint8_t * t_out, size_t t_max, size_t * t_n ) {

  uint32_t acc = 0;
  int      bits = 0;
  size_t   n    = 0;
  if ( t_len % 4 ) {

    return false;  // padded groups of four characters only
  }
  for ( size_t i = 0; i < t_len; ++i ) {

    if ( '=' == t_in[i] ) {

      if ( t_len - i > 2 || ( t_len - i == 2 && '=' != t_in[i + 1] ) ) {

        return false;  // at most "==", and nothing after it
      }
      break;
    }
    int d = b64Index( t_in[i] );
    if ( d < 0 ) {

      return false;
    }
    acc = ( acc << 6 ) | (uint32_t)d;
    bits += 6;
    if ( bits >= 8 ) {

      bits -= 8;
      if ( n >= t_max ) {

        return false;
      }
      t_out[n++] = (uint8_t)( acc >> bits );
    }
  }
  if ( acc & ( ( 1u << bits ) - 1u ) ) {

    return false;  // the bits after the last byte must be zero (one encoding per byte string)
  }
  *t_n = n;
  return true;
}
