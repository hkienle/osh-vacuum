// arena.h – Bump allocator over one block: a compiled graph or a loaded driver allocates once and frees once.
// Allocations are 8-byte aligned and zeroed; there is no individual free.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
  uint8_t * base;
  size_t    cap;
  size_t    used;
  bool      failed;  // set when a request did not fit
} arena_t;

// Rounds a size up to the arena alignment; use it when measuring how big an arena must be.
size_t arenaAlign( size_t t_size );

// Allocates the backing block (memAlloc with t_flags). False if memory is short.
bool arenaCreate( arena_t * t_a, size_t t_cap, uint32_t t_flags );

// Frees the backing block and resets the arena.
void arenaDestroy( arena_t * t_a );

// Returns t_size zeroed bytes, or NULL (and sets failed) if they do not fit.
void * arenaAlloc( arena_t * t_a, size_t t_size );

// Copies at most t_max characters of a string into the arena; NULL on overflow.
char * arenaStrdup( arena_t * t_a, const char * t_s, size_t t_max );
