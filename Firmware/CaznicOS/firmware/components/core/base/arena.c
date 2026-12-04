// arena.c – Bump allocator over one block: a compiled graph or a loaded driver allocates once and frees once.
// Allocations are 8-byte aligned and zeroed; there is no individual free.
#include "base/arena.h"

#include <string.h>

#include "base/mem.h"

static const size_t kAlign = 8;

size_t arenaAlign( size_t t_size ) { return ( t_size + kAlign - 1 ) & ~( kAlign - 1 ); }

bool arenaCreate( arena_t * t_a, size_t t_cap, uint32_t t_flags ) {

  memset( t_a, 0, sizeof *t_a );
  t_a->base = memAlloc( arenaAlign( t_cap ), t_flags );
  if ( !t_a->base ) {

    t_a->failed = true;
    return false;
  }
  t_a->cap = arenaAlign( t_cap );
  return true;
}

void arenaDestroy( arena_t * t_a ) {

  memFree( t_a->base );
  memset( t_a, 0, sizeof *t_a );
}

void * arenaAlloc( arena_t * t_a, size_t t_size ) {

  size_t n = arenaAlign( t_size ? t_size : 1 );
  if ( !t_a->base || t_a->used + n > t_a->cap ) {

    t_a->failed = true;
    return NULL;
  }
  void * p = t_a->base + t_a->used;
  t_a->used += n;
  memset( p, 0, n );
  return p;
}

char * arenaStrdup( arena_t * t_a, const char * t_s, size_t t_max ) {

  size_t n = strlen( t_s );
  if ( n > t_max ) {

    n = t_max;
  }
  char * p = arenaAlloc( t_a, n + 1 );
  if ( p ) {

    memcpy( p, t_s, n );
    p[n] = 0;
  }
  return p;
}
