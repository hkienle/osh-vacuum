// string.h – The memory and string functions of code blocks (wasm builds only; native builds use the system header).
// Implemented by sdk/runtime/string.c. The mem* names map to compiler builtins, so small fixed-size copies become plain
// loads and stores instead of calls (-ffreestanding turns that off for the plain names).
#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void * memcpy( void * __restrict d, const void * __restrict s, size_t n );
void * memset( void * d, int c, size_t n );
void * memmove( void * d, const void * s, size_t n );
int    memcmp( const void * a, const void * b, size_t n );
size_t strlen( const char * s );
int    strcmp( const char * a, const char * b );
char * strncpy( char * __restrict d, const char * __restrict s, size_t n );

#ifndef CZ_RUNTIME_STRING
#define memcpy( d, s, n )  __builtin_memcpy( ( d ), ( s ), ( n ) )
#define memset( d, c, n )  __builtin_memset( ( d ), ( c ), ( n ) )
#define memmove( d, s, n ) __builtin_memmove( ( d ), ( s ), ( n ) )
#define memcmp( a, b, n )  __builtin_memcmp( ( a ), ( b ), ( n ) )
#define strlen( s )        __builtin_strlen( ( s ) )
#endif

#ifdef __cplusplus
}
#endif
