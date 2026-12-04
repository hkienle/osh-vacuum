// cz_fmt.c – cz_fmt, cz_vfmt and cz_logf (caznic_driver.h): a small snprintf for code blocks.
//
// Conversions d i u x X c s f F e E g G %; flags - 0 + space; width and precision (digits or *); lengths hh h l ll z.
// Anything else is printed as written. Widths are capped at kWidthMax and precisions at kPrecMax, so a stray format
// cannot spend the instruction budget. Floats are expanded exactly into a big decimal integer and rounded half to even,
// with integer arithmetic only: the wasm and the native build print the same digits.
//
// Built into every wasm module, and once into the native firmware (it calls the C back end's cz_log there).
#include <limits.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "caznic_driver.h"

enum {
  kWidthMax  = 1024,
  kPrecMax   = 100,
  kLimbs     = 90,                         // base-1e9 limbs: 2^53 × 5^1074 (subnormals) has 767 digits
  kDigitsMax = kLimbs * 9,
  kBodyMax   = 309 + 1 + kPrecMax + 8,     // "%f" of DBL_MAX with kPrecMax decimals; "%e" needs less
  kIntMax    = kPrecMax + 24,              // zeros up to the precision, then the digits of a 64-bit value
};

typedef struct {
  char * buf;
  size_t cap;
  size_t len;  // what the whole output needs, written or not
} sink_t;

typedef struct {
  bool left, zero, plus, space;
  int  width;
  int  prec;  // -1: not given
} spec_t;

static void put( sink_t * t_o, char t_c ) {

  if ( t_o->len + 1 < t_o->cap ) {

    t_o->buf[t_o->len] = t_c;
  }
  t_o->len++;
}

static void putRun( sink_t * t_o, char t_c, int t_n ) {

  while ( t_n-- > 0 ) {

    put( t_o, t_c );
  }
}

// Sign, padding and body within the field width; zero padding goes between sign and body.
static void field( sink_t * t_o, const spec_t * t_s, char t_sign, const char * t_body, int t_n, bool t_zeroOk ) {

  int  len  = t_n + ( t_sign ? 1 : 0 );
  int  pad  = t_s->width > len ? t_s->width - len : 0;
  bool zero = t_s->zero && t_zeroOk && !t_s->left;
  if ( !t_s->left && !zero ) putRun( t_o, ' ', pad );
  if ( t_sign ) put( t_o, t_sign );
  if ( zero ) putRun( t_o, '0', pad );
  for ( int k = 0; k < t_n; ++k ) {

    put( t_o, t_body[k] );
  }
  if ( t_s->left ) putRun( t_o, ' ', pad );
}

static char signOf( const spec_t * t_s, bool t_neg ) { return t_neg ? '-' : t_s->plus ? '+' : t_s->space ? ' ' : 0; }

// ---------------------------------------------------------------- integers

static void fmtInt( sink_t * t_o, const spec_t * t_s, uint64_t t_v, char t_sign, unsigned t_base, bool t_upper ) {

  const char * digits = t_upper ? "0123456789ABCDEF" : "0123456789abcdef";
  char         rev[24];
  char         body[kIntMax];
  int          n = 0, k = 0;
  while ( t_v ) {

    rev[n++] = digits[t_v % t_base];
    t_v /= t_base;
  }
  int prec = t_s->prec < 0 ? 1 : t_s->prec > kPrecMax ? kPrecMax : t_s->prec;
  for ( int z = n; z < prec; ++z ) {

    body[k++] = '0';
  }
  while ( n ) {

    body[k++] = rev[--n];
  }
  // A precision turns zero padding off, as in printf.
  field( t_o, t_s, t_sign, body, k, t_s->prec < 0 );
}

// ---------------------------------------------------------------- floats

typedef struct {
  char d[kDigitsMax];
  int  n;    // significant digits in d, without trailing zeros; 0 for zero
  int  exp;  // the value is 0.d[0]d[1]… × 10^exp
} dec_t;

static const uint32_t kPow5[14] = { 1u,       5u,        25u,        125u,       625u,        3125u,       15625u,
                                    78125u,   390625u,   1953125u,   9765625u,   48828125u,   244140625u,  1220703125u };

// l × t_f in base 1e9; t_f < 2^31, so a limb times t_f plus the carry stays below 2^64.
static void mulSmall( uint32_t * t_l, int * t_nl, uint32_t t_f ) {

  uint64_t carry = 0;
  for ( int k = 0; k < *t_nl; ++k ) {

    uint64_t x = (uint64_t)t_l[k] * t_f + carry;
    t_l[k]     = (uint32_t)( x % 1000000000u );
    carry      = x / 1000000000u;
  }
  while ( carry ) {

    t_l[( *t_nl )++] = (uint32_t)( carry % 1000000000u );
    carry /= 1000000000u;
  }
}

// The exact decimal digits of |t_v| (finite). A double is m × 2^e2: for e2 ≥ 0 that is an integer; for e2 < 0 it is
// m × 5^-e2 / 10^-e2, whose digits are those of the integer m × 5^-e2.
static void decExact( double t_v, dec_t * t_t ) {

  union {
    double   f;
    uint64_t u;
  } bits         = { t_v };
  uint64_t m     = bits.u & 0xFFFFFFFFFFFFFull;
  int      e     = (int)( bits.u >> 52 ) & 0x7FF;
  int      e2    = e ? e - 1075 : -1074;
  uint32_t limb[kLimbs];
  int      nl = 0, n = 0, frac = 0;
  m |= e ? 1ull << 52 : 0;
  if ( !m ) {

    t_t->n   = 0;
    t_t->exp = 1;
    return;
  }
  while ( !( m & 1 ) ) {

    m >>= 1;
    e2++;
  }
  while ( m ) {

    limb[nl++] = (uint32_t)( m % 1000000000u );
    m /= 1000000000u;
  }
  if ( e2 < 0 ) {

    frac = -e2;
  }
  while ( e2 > 0 ) {

    int k = e2 < 29 ? e2 : 29;
    mulSmall( limb, &nl, 1u << k );
    e2 -= k;
  }
  while ( e2 < 0 ) {

    int k = -e2 < 13 ? -e2 : 13;
    mulSmall( limb, &nl, kPow5[k] );
    e2 += k;
  }
  char     top[10];
  int      tn = 0;
  uint32_t x  = limb[nl - 1];
  do {

    top[tn++] = (char)( '0' + x % 10 );
    x /= 10;
  } while ( x );
  while ( tn ) {

    t_t->d[n++] = top[--tn];
  }
  for ( int k = nl - 2; k >= 0; --k ) {

    x = limb[k];
    for ( int j = 8; j >= 0; --j ) {

      t_t->d[n + j] = (char)( '0' + x % 10 );
      x /= 10;
    }
    n += 9;
  }
  t_t->exp = n - frac;
  while ( n > 0 && '0' == t_t->d[n - 1] ) {

    n--;
  }
  t_t->n = n;
}

// Keeps the first t_keep digits, rounding half to even on the exact value.
static void decRound( dec_t * t_t, int t_keep ) {

  if ( t_keep >= t_t->n ) {

    return;
  }
  if ( t_keep < 0 ) {

    t_t->n = 0;  // below half a unit of the last kept place
    return;
  }
  char r    = t_t->d[t_keep];
  bool odd  = t_keep > 0 && ( ( t_t->d[t_keep - 1] - '0' ) & 1 );
  bool up   = r > '5' || ( '5' == r && ( t_keep + 1 < t_t->n || odd ) );
  int  k    = t_keep - 1;
  t_t->n    = t_keep;
  if ( up ) {

    while ( k >= 0 && '9' == t_t->d[k] ) {

      k--;
    }
    if ( k < 0 ) {

      t_t->d[0] = '1';
      t_t->n    = 1;
      t_t->exp++;
    }
    else {

      t_t->d[k]++;
      t_t->n = k + 1;
    }
  }
  while ( t_t->n > 0 && '0' == t_t->d[t_t->n - 1] ) {

    t_t->n--;
  }
}

static char digitAt( const dec_t * t_t, int t_i ) { return t_i >= 0 && t_i < t_t->n ? t_t->d[t_i] : '0'; }

static int bodyF( const dec_t * t_t, int t_prec, char * t_b ) {

  int k = 0;
  if ( !t_t->n || t_t->exp <= 0 ) {

    t_b[k++] = '0';
  }
  else {

    for ( int i = 0; i < t_t->exp; ++i ) {

      t_b[k++] = digitAt( t_t, i );
    }
  }
  if ( t_prec > 0 ) {

    t_b[k++] = '.';
    for ( int j = 0; j < t_prec; ++j ) {

      t_b[k++] = t_t->n ? digitAt( t_t, t_t->exp + j ) : '0';
    }
  }
  return k;
}

static int bodyE( const dec_t * t_t, int t_prec, bool t_upper, char * t_b ) {

  int k = 0;
  int x = t_t->n ? t_t->exp - 1 : 0;
  t_b[k++] = digitAt( t_t, 0 );
  if ( t_prec > 0 ) {

    t_b[k++] = '.';
    for ( int j = 1; j <= t_prec; ++j ) {

      t_b[k++] = digitAt( t_t, j );
    }
  }
  t_b[k++] = t_upper ? 'E' : 'e';
  t_b[k++] = x < 0 ? '-' : '+';
  x        = x < 0 ? -x : x;
  if ( x >= 100 ) t_b[k++] = (char)( '0' + x / 100 );
  t_b[k++] = (char)( '0' + x / 10 % 10 );
  t_b[k++] = (char)( '0' + x % 10 );
  return k;
}

// %g drops trailing zeros of the fraction, and the point when nothing is left of it.
static int trimZeros( char * t_b, int t_n ) {

  int e = 0, dot = 0;
  while ( e < t_n && 'e' != ( t_b[e] | 0x20 ) ) {

    e++;
  }
  while ( dot < e && '.' != t_b[dot] ) {

    dot++;
  }
  if ( dot == e ) {

    return t_n;
  }
  int end = e;
  while ( end > dot + 1 && '0' == t_b[end - 1] ) {

    end--;
  }
  end = end == dot + 1 ? dot : end;
  for ( int k = e; k < t_n; ++k ) {

    t_b[end + k - e] = t_b[k];
  }
  return end + t_n - e;
}

static void fmtFloat( sink_t * t_o, const spec_t * t_s, double t_v, char t_conv ) {

  union {
    double   f;
    uint64_t u;
  } bits            = { t_v };
  bool   upper      = t_conv >= 'A' && t_conv <= 'Z';
  char   conv       = (char)( t_conv | 0x20 );
  char   sign       = signOf( t_s, bits.u >> 63 );
  int    prec       = t_s->prec < 0 ? 6 : t_s->prec > kPrecMax ? kPrecMax : t_s->prec;
  dec_t  t;
  char   body[kBodyMax];
  int    n;
  if ( 0x7FF == ( ( bits.u >> 52 ) & 0x7FF ) ) {

    bool nan = bits.u & 0xFFFFFFFFFFFFFull;
    field( t_o, t_s, sign, nan ? ( upper ? "NAN" : "nan" ) : ( upper ? "INF" : "inf" ), 3, false );
    return;
  }
  decExact( t_v, &t );
  if ( 'f' == conv ) {

    decRound( &t, t.exp + prec );
    n = bodyF( &t, prec, body );
  }
  else if ( 'e' == conv ) {

    decRound( &t, prec + 1 );
    n = bodyE( &t, prec, upper, body );
  }
  else {

    // %g: P significant digits; %e style when the exponent X is below -4 or not below P, else %f with P - 1 - X.
    int p = prec ? prec : 1;
    decRound( &t, p );
    int x = t.n ? t.exp - 1 : 0;
    n     = p > x && x >= -4 ? bodyF( &t, p - 1 - x, body ) : bodyE( &t, p - 1, upper, body );
    n     = trimZeros( body, n );
  }
  field( t_o, t_s, sign, body, n, true );
}

// ---------------------------------------------------------------- the format string

static int number( const char ** t_p, int t_max ) {

  int v = 0;
  while ( **t_p >= '0' && **t_p <= '9' ) {

    v = v * 10 + ( **t_p - '0' );
    v = v > t_max ? t_max : v;
    ( *t_p )++;
  }
  return v;
}

int cz_vfmt( char * buf, size_t n, const char * fmt, va_list ap ) {

  sink_t o = { buf, n, 0 };
  for ( const char * p = fmt; *p; ++p ) {

    if ( '%' != *p ) {

      put( &o, *p );
      continue;
    }
    const char * start = p++;
    spec_t       s     = { .prec = -1 };
    for ( ;; p++ ) {

      if ( '-' == *p ) s.left = true;
      else if ( '0' == *p ) s.zero = true;
      else if ( '+' == *p ) s.plus = true;
      else if ( ' ' == *p ) s.space = true;
      else break;
    }
    if ( '*' == *p ) {

      int w = va_arg( ap, int );
      s.left |= w < 0;
      w       = w < 0 ? ( w < -kWidthMax ? kWidthMax : -w ) : w;
      s.width = w > kWidthMax ? kWidthMax : w;
      p++;
    }
    else {

      s.width = number( &p, kWidthMax );
    }
    if ( '.' == *p ) {

      p++;
      if ( '*' == *p ) {

        int q  = va_arg( ap, int );
        s.prec = q < 0 ? -1 : q > kPrecMax ? kPrecMax : q;
        p++;
      }
      else {

        s.prec = number( &p, kPrecMax );
      }
    }
    int len = 0;  // -2 hh, -1 h, 0 int, 1 l, 2 ll, 3 z
    if ( 'h' == *p ) {

      len = 'h' == p[1] ? -2 : -1;
      p += 'h' == p[1] ? 2 : 1;
    }
    else if ( 'l' == *p ) {

      len = 'l' == p[1] ? 2 : 1;
      p += 'l' == p[1] ? 2 : 1;
    }
    else if ( 'z' == *p ) {

      len = 3;
      p++;
    }
    switch ( *p ) {

      case 'd':
      case 'i': {

        int64_t v = -2 == len ? (signed char)va_arg( ap, int )
                  : -1 == len ? (short)va_arg( ap, int )
                  : 1 == len  ? va_arg( ap, long )
                  : 2 == len  ? va_arg( ap, long long )
                  : 3 == len  ? va_arg( ap, ptrdiff_t )
                              : va_arg( ap, int );
        fmtInt( &o, &s, v < 0 ? 0 - (uint64_t)v : (uint64_t)v, signOf( &s, v < 0 ), 10, false );
        break;
      }
      case 'u':
      case 'x':
      case 'X': {

        uint64_t v = -2 == len ? (unsigned char)va_arg( ap, unsigned )
                   : -1 == len ? (unsigned short)va_arg( ap, unsigned )
                   : 1 == len  ? va_arg( ap, unsigned long )
                   : 2 == len  ? va_arg( ap, unsigned long long )
                   : 3 == len  ? va_arg( ap, size_t )
                               : va_arg( ap, unsigned );
        fmtInt( &o, &s, v, 0, 'u' == *p ? 10 : 16, 'X' == *p );
        break;
      }
      case 'c': {

        char c = (char)va_arg( ap, int );
        field( &o, &s, 0, &c, 1, false );
        break;
      }
      case 's': {

        const char * str = va_arg( ap, const char * );
        int          k   = 0;
        str              = str ? str : "(null)";
        while ( ( s.prec < 0 || k < s.prec ) && str[k] ) {

          k++;
        }
        field( &o, &s, 0, str, k, false );
        break;
      }
      case 'f':
      case 'F':
      case 'e':
      case 'E':
      case 'g':
      case 'G': fmtFloat( &o, &s, va_arg( ap, double ), *p ); break;
      case '%': put( &o, '%' ); break;
      default:
        // Unknown or cut off: print the directive as it was written.
        for ( const char * q = start; q <= p && *q; ++q ) {

          put( &o, *q );
        }
        p -= !*p;
        break;
    }
  }
  if ( n ) {

    buf[o.len < n ? o.len : n - 1] = 0;
  }
  return o.len > INT_MAX ? INT_MAX : (int)o.len;
}

int cz_fmt( char * buf, size_t n, const char * fmt, ... ) {

  va_list ap;
  va_start( ap, fmt );
  int r = cz_vfmt( buf, n, fmt, ap );
  va_end( ap );
  return r;
}

void cz_logf( const char * fmt, ... ) {

  char    line[CZ_LOG_MAX];
  va_list ap;
  va_start( ap, fmt );
  cz_vfmt( line, sizeof line, fmt, ap );
  va_end( ap );
  cz_log( line );
}
