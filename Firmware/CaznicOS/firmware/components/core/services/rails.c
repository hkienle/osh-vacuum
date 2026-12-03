// rails.c – Rail switching by reference count. The rail state is applied to the HAL immediately; callers from the
// control, io, safety and link tasks are serialised by a short critical section.
#include "services/rails.h"

#include <string.h>

typedef struct {
  uint8_t  holds;
  bool     blocked;
  bool     on;
  uint32_t gen;
  uint32_t onAtMs;
} rail_t;

static rail_t m_rails[RAIL_COUNT];

static void apply( hal_rail_t t_rail ) {

  rail_t * r    = &m_rails[t_rail];
  bool     want = r->holds > 0 && !r->blocked;
  if ( want == r->on ) {

    return;
  }
  r->on = want;
  if ( want ) {

    r->gen++;
    r->onAtMs = halNowMs();
  }
  halRailSet( t_rail, want );
}

void railsInit( void ) {

  memset( m_rails, 0, sizeof m_rails );
  for ( int k = 0; k < RAIL_COUNT; ++k ) {

    halRailSet( (hal_rail_t)k, false );
  }
}

void railsHold( hal_rail_t t_rail ) {

  if ( t_rail >= RAIL_COUNT ) {

    return;
  }
  halCriticalEnter();
  if ( m_rails[t_rail].holds < UINT8_MAX ) {

    m_rails[t_rail].holds++;
  }
  apply( t_rail );
  halCriticalExit();
}

void railsRelease( hal_rail_t t_rail ) {

  if ( t_rail >= RAIL_COUNT ) {

    return;
  }
  halCriticalEnter();
  if ( m_rails[t_rail].holds > 0 ) {

    m_rails[t_rail].holds--;
  }
  apply( t_rail );
  halCriticalExit();
}

void railsBlock( hal_rail_t t_rail, bool t_blocked ) {

  if ( t_rail >= RAIL_COUNT ) {

    return;
  }
  halCriticalEnter();
  m_rails[t_rail].blocked = t_blocked;
  apply( t_rail );
  halCriticalExit();
}

bool railsBlocked( hal_rail_t t_rail ) { return t_rail < RAIL_COUNT && m_rails[t_rail].blocked; }

bool railsOn( hal_rail_t t_rail ) { return t_rail < RAIL_COUNT && m_rails[t_rail].on; }

uint8_t railsHolds( hal_rail_t t_rail ) { return t_rail < RAIL_COUNT ? m_rails[t_rail].holds : 0; }

uint32_t railsGeneration( hal_rail_t t_rail ) { return t_rail < RAIL_COUNT ? m_rails[t_rail].gen : 0; }

uint32_t railsOnForMs( hal_rail_t t_rail ) {

  if ( !railsOn( t_rail ) ) {

    return 0;
  }
  uint32_t ms = halNowMs() - m_rails[t_rail].onAtMs;
  return ms ? ms : 1;  // 0 means "off"
}

const char * railName( hal_rail_t t_rail ) { return RAIL_5V_EXT == t_rail ? "5v" : "3v3"; }
