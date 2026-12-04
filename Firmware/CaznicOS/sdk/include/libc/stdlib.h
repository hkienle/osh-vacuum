// stdlib.h – What code blocks get of stdlib.h (wasm builds only; native builds use the system header). There is no
// malloc: cz_alloc (caznic_driver.h) hands out memory from a fixed arena.
#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

static inline int       abs( int v ) { return v < 0 ? -v : v; }
static inline long      labs( long v ) { return v < 0 ? -v : v; }
static inline long long llabs( long long v ) { return v < 0 ? -v : v; }

// Ends the call with a trap (the node reports "trap").
__attribute__( ( noreturn ) ) static inline void abort( void ) { __builtin_trap(); }

#ifdef __cplusplus
}
#endif
