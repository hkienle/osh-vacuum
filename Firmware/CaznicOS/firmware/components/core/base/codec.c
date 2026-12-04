// codec.c – CRC-32 (IEEE 802.3, as used by zlib and the app), Base64 for chunked transfers (PLAN §6.3) and SHA-256
// (FIPS 180-2) for code packages. Bitwise CRC (no table) keeps the flash footprint small; transfers are a few kB per
// second at most. SHA-256 runs over at most 192 kB per install, so the plain compression function is fast enough.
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

// ---------------------------------------------------------------- SHA-256

static const uint32_t kSha256K[64] = {
  0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
  0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
  0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
  0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
  0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
  0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
  0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

static uint32_t ror( uint32_t t_x, unsigned t_n ) { return ( t_x >> t_n ) | ( t_x << ( 32 - t_n ) ); }

static void sha256Block( codec_sha256_t * t_s, const uint8_t * t_p ) {

  uint32_t w[64], v[8];
  for ( int k = 0; k < 16; ++k ) {

    w[k] = (uint32_t)t_p[4 * k] << 24 | (uint32_t)t_p[4 * k + 1] << 16 | (uint32_t)t_p[4 * k + 2] << 8 | t_p[4 * k + 3];
  }
  for ( int k = 16; k < 64; ++k ) {

    uint32_t s0 = ror( w[k - 15], 7 ) ^ ror( w[k - 15], 18 ) ^ ( w[k - 15] >> 3 );
    uint32_t s1 = ror( w[k - 2], 17 ) ^ ror( w[k - 2], 19 ) ^ ( w[k - 2] >> 10 );
    w[k]        = w[k - 16] + s0 + w[k - 7] + s1;
  }
  memcpy( v, t_s->h, sizeof v );
  for ( int k = 0; k < 64; ++k ) {

    uint32_t s1 = ror( v[4], 6 ) ^ ror( v[4], 11 ) ^ ror( v[4], 25 );
    uint32_t ch = ( v[4] & v[5] ) ^ ( ~v[4] & v[6] );
    uint32_t t1 = v[7] + s1 + ch + kSha256K[k] + w[k];
    uint32_t s0 = ror( v[0], 2 ) ^ ror( v[0], 13 ) ^ ror( v[0], 22 );
    uint32_t mj = ( v[0] & v[1] ) ^ ( v[0] & v[2] ) ^ ( v[1] & v[2] );
    memmove( v + 1, v, 7 * sizeof v[0] );
    v[4] += t1;
    v[0] = t1 + s0 + mj;
  }
  for ( int k = 0; k < 8; ++k ) {

    t_s->h[k] += v[k];
  }
}

void codecSha256Init( codec_sha256_t * t_s ) {

  static const uint32_t kH0[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                   0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
  memset( t_s, 0, sizeof *t_s );
  memcpy( t_s->h, kH0, sizeof kH0 );
}

void codecSha256Update( codec_sha256_t * t_s, const void * t_data, size_t t_n ) {

  const uint8_t * p = t_data;
  t_s->bytes += t_n;
  while ( t_n ) {

    size_t take = 64 - t_s->n < t_n ? 64 - t_s->n : t_n;
    memcpy( t_s->buf + t_s->n, p, take );
    t_s->n += take;
    p += take;
    t_n -= take;
    if ( 64 == t_s->n ) {

      sha256Block( t_s, t_s->buf );
      t_s->n = 0;
    }
  }
}

void codecSha256Final( codec_sha256_t * t_s, uint8_t t_out[kSha256Bytes] ) {

  uint64_t bits = t_s->bytes * 8u;
  uint8_t  pad  = 0x80;
  codecSha256Update( t_s, &pad, 1 );
  pad = 0;
  while ( 56 != t_s->n ) {

    codecSha256Update( t_s, &pad, 1 );
  }
  uint8_t len[8];
  for ( int k = 0; k < 8; ++k ) {

    len[k] = (uint8_t)( bits >> ( 56 - 8 * k ) );
  }
  codecSha256Update( t_s, len, 8 );
  for ( int k = 0; k < 8; ++k ) {

    t_out[4 * k]     = (uint8_t)( t_s->h[k] >> 24 );
    t_out[4 * k + 1] = (uint8_t)( t_s->h[k] >> 16 );
    t_out[4 * k + 2] = (uint8_t)( t_s->h[k] >> 8 );
    t_out[4 * k + 3] = (uint8_t)t_s->h[k];
  }
}

void codecSha256( const void * t_data, size_t t_n, uint8_t t_out[kSha256Bytes] ) {

  codec_sha256_t s;
  codecSha256Init( &s );
  codecSha256Update( &s, t_data, t_n );
  codecSha256Final( &s, t_out );
}

void codecSha256Hex( const void * t_data, size_t t_n, char t_out[kSha256Hex + 1] ) {

  uint8_t h[kSha256Bytes];
  codecSha256( t_data, t_n, h );
  codecHex( h, sizeof h, t_out );
}

void codecHex( const uint8_t * t_in, size_t t_n, char * t_out ) {

  static const char kDigits[] = "0123456789abcdef";
  for ( size_t k = 0; k < t_n; ++k ) {

    t_out[2 * k]     = kDigits[t_in[k] >> 4];
    t_out[2 * k + 1] = kDigits[t_in[k] & 15];
  }
  t_out[2 * t_n] = 0;
}

bool codecSha256HexValid( const char * t_s ) {

  return t_s && kSha256Hex == strlen( t_s ) && kSha256Hex == strspn( t_s, "0123456789abcdef" );
}
