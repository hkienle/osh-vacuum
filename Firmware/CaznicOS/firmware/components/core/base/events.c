// events.c – Queue of device events from any layer to the link layer (PLAN §6.2).
// A ring of fixed-size records guarded by a critical section; producers never block and never allocate.
#include "base/events.h"

#include <string.h>

#include "base/err.h"
#include "hal/hal.h"

enum { kQueueLen = 48 };

static event_t  m_ring[kQueueLen];
static uint16_t m_head    = 0;  // next to read
static uint16_t m_count   = 0;
static uint32_t m_dropped = 0;

void eventsInit( void ) {

  halCriticalEnter();
  m_head    = 0;
  m_count   = 0;
  m_dropped = 0;
  halCriticalExit();
}

void eventsPostFull( const event_t * t_evt ) {

  halCriticalEnter();
  if ( m_count == kQueueLen ) {

    m_head = (uint16_t)( ( m_head + 1 ) % kQueueLen );
    m_count--;
    m_dropped++;
  }
  m_ring[( m_head + m_count ) % kQueueLen] = *t_evt;
  m_count++;
  halCriticalExit();
}

void eventsPost( event_kind_t t_kind, const char * t_a, const char * t_b, int32_t t_n1, int32_t t_n2 ) {

  event_t e;
  memset( &e, 0, sizeof e );
  e.kind = (uint8_t)t_kind;
  strCopy( e.a, sizeof e.a, t_a );
  strCopy( e.b, sizeof e.b, t_b );
  e.n1 = t_n1;
  e.n2 = t_n2;
  eventsPostFull( &e );
}

bool eventsTake( event_t * t_out ) {

  bool ok = false;
  halCriticalEnter();
  if ( m_count ) {

    *t_out = m_ring[m_head];
    m_head = (uint16_t)( ( m_head + 1 ) % kQueueLen );
    m_count--;
    ok = true;
  }
  halCriticalExit();
  return ok;
}

uint32_t eventsDropped( void ) { return m_dropped; }
