// mem.h – Explicit memory placement for the core: fast internal RAM or big PSRAM (PLAN §3.5).
// Every allocation of the core goes through here so tests can prove that ticks and ISRs never allocate.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "hal/hal.h"

enum { MEM_FAST = HAL_MEM_FAST, MEM_BIG = HAL_MEM_BIG };

// Allocates t_size bytes with the given placement (MEM_FAST or MEM_BIG). NULL on failure.
void * memAlloc( size_t t_size, uint32_t t_flags );

// Allocates and zeroes t_size bytes.
void * memCalloc( size_t t_size, uint32_t t_flags );

// Frees a block from memAlloc / memCalloc; NULL is ignored.
void memFree( void * t_ptr );

// Number of successful allocations since boot. Tests compare it around code that must not allocate.
uint32_t memAllocCount( void );

// Number of blocks currently allocated (allocations minus frees), for leak checks in tests.
int32_t memLiveBlocks( void );

// Number of allocations that failed since boot. Code that builds through libraries which swallow a failed allocation
// (cJSON leaves an item out) compares it before and after to tell an incomplete result from a complete one.
uint32_t memFailCount( void );
