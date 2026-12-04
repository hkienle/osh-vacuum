// mem.c – Explicit memory placement for the core: fast internal RAM or big PSRAM (PLAN §3.5).
// Thin layer over halMemAlloc with counters for the no-allocation-in-tick tests.
#include "base/mem.h"

#include <string.h>

static uint32_t m_allocs = 0;
static int32_t  m_live   = 0;
static uint32_t m_failed = 0;

void * memAlloc( size_t t_size, uint32_t t_flags ) {

  void * p = halMemAlloc( t_size ? t_size : 1, t_flags );
  halCriticalEnter();
  if ( p ) {

    m_allocs++;
    m_live++;
  } else {

    m_failed++;
  }
  halCriticalExit();
  return p;
}

void * memCalloc( size_t t_size, uint32_t t_flags ) {

  void * p = memAlloc( t_size, t_flags );
  if ( p ) {

    memset( p, 0, t_size );
  }
  return p;
}

void memFree( void * t_ptr ) {

  if ( !t_ptr ) {

    return;
  }
  halMemFree( t_ptr );
  halCriticalEnter();
  m_live--;
  halCriticalExit();
}

uint32_t memAllocCount( void ) { return m_allocs; }

int32_t memLiveBlocks( void ) { return m_live; }

uint32_t memFailCount( void ) { return m_failed; }
