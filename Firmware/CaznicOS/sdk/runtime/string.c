// string.c – The memory and string functions of wasm code blocks (sdk/include/libc/string.h). The compiler also calls
// memcpy, memset and memmove itself (struct copies, large initialisers), since the module has no bulk-memory
// instructions. Plain loops: -ffreestanding keeps clang from turning them back into calls to themselves.
#define CZ_RUNTIME_STRING
#include <stdint.h>
#include <string.h>

// Word access to bytes of any type.
typedef uint32_t __attribute__( ( __may_alias__ ) ) word_t;

void * memcpy( void * __restrict d, const void * __restrict s, size_t n ) {

  unsigned char *       dp = d;
  const unsigned char * sp = s;
  // Word copies when both sides are aligned: a quarter of the instructions under the budget.
  if ( 0 == ( ( (uintptr_t)dp | (uintptr_t)sp ) & 3 ) ) {

    for ( ; n >= 4; n -= 4, dp += 4, sp += 4 ) {

      *(word_t *)dp = *(const word_t *)sp;
    }
  }
  while ( n-- ) {

    *dp++ = *sp++;
  }
  return d;
}

void * memset( void * d, int c, size_t n ) {

  unsigned char * dp = d;
  unsigned char   b  = (unsigned char)c;
  while ( n && ( (uintptr_t)dp & 3 ) ) {

    *dp++ = b;
    n--;
  }
  uint32_t w = b * 0x01010101u;
  for ( ; n >= 4; n -= 4, dp += 4 ) {

    *(word_t *)dp = w;
  }
  while ( n-- ) {

    *dp++ = b;
  }
  return d;
}

void * memmove( void * d, const void * s, size_t n ) {

  unsigned char *       dp = d;
  const unsigned char * sp = s;
  if ( dp == sp || 0 == n ) {

    return d;
  }
  if ( dp < sp || dp >= sp + n ) {

    return memcpy( d, s, n );
  }
  // Overlapping with the destination above the source: copy backwards.
  while ( n-- ) {

    dp[n] = sp[n];
  }
  return d;
}

int memcmp( const void * a, const void * b, size_t n ) {

  const unsigned char * ap = a;
  const unsigned char * bp = b;
  for ( ; n; n--, ap++, bp++ ) {

    if ( *ap != *bp ) {

      return *ap - *bp;
    }
  }
  return 0;
}

size_t strlen( const char * s ) {

  const char * p = s;
  while ( *p ) {

    p++;
  }
  return (size_t)( p - s );
}

int strcmp( const char * a, const char * b ) {

  while ( *a && *a == *b ) {

    a++;
    b++;
  }
  return *(const unsigned char *)a - *(const unsigned char *)b;
}

char * strncpy( char * __restrict d, const char * __restrict s, size_t n ) {

  size_t k = 0;
  for ( ; k < n && s[k]; ++k ) {

    d[k] = s[k];
  }
  for ( ; k < n; ++k ) {

    d[k] = 0;
  }
  return d;
}
