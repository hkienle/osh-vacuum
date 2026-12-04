// cz_alloc.c – cz_alloc (caznic_driver.h): 8-byte aligned blocks from a fixed arena, never freed. In wasm the arena is
// the free part of the instance's linear memory; natively it is a static array per package (CZ_NATIVE_ARENA bytes),
// since the native back end compiles this file once per package.
#include "caznic_driver.h"

#ifdef __wasm__

// wasm-ld places stack, data and then the heap (--stack-first) and defines both ends of the heap.
extern unsigned char __heap_base[];
extern unsigned char __heap_end[] __attribute__( ( weak ) );

static uintptr_t s_next;
static uintptr_t s_end;

static void arenaOpen( void ) {

  s_next = (uintptr_t)__heap_base;
  s_end  = __heap_end ? (uintptr_t)__heap_end : (uintptr_t)__builtin_wasm_memory_size( 0 ) * 65536u;
}

#else

#ifndef CZ_NATIVE_ARENA
#define CZ_NATIVE_ARENA 65536
#endif

static unsigned char s_arena[CZ_NATIVE_ARENA] __attribute__( ( aligned( 8 ) ) );
static uintptr_t     s_next;
static uintptr_t     s_end;

static void arenaOpen( void ) {

  s_next = (uintptr_t)s_arena;
  s_end  = (uintptr_t)s_arena + sizeof s_arena;
}

#endif

void * cz_alloc( size_t n ) {

  if ( !s_next ) {

    arenaOpen();
  }
  uintptr_t at = ( s_next + 7u ) & ~(uintptr_t)7u;
  if ( at > s_end || n > s_end - at ) {

    return NULL;
  }
  s_next = at + n;
  return (void *)at;
}
