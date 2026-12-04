// brush.c – BRUSH_EN follows the owner's request while safety allows outputs. IO45 is a strapping pin; the HAL only
// drives it after boot (PLAN §3.8c), so this module simply writes the level every tick.
#include "services/brush.h"

#include "hal/hal.h"
#include "services/safety.h"

static bool m_owned;
static bool m_request;
static bool m_on;
static bool m_needRelease;  // requested while safety blocked or inhibited it: wait for the request to drop

void brushInit( void ) {

  m_owned       = false;
  m_request     = false;
  m_on          = false;
  m_needRelease = false;
  halBrushEnable( false );
}

err_t brushClaim( void ) {

  if ( m_owned ) {

    return ERR_BUSY;
  }
  m_owned   = true;
  m_request = false;
  return ERR_OK;
}

void brushRelease( void ) {

  m_owned   = false;
  m_request = false;
}

void brushRequest( bool t_on ) { m_request = t_on; }

void brushStep( void ) {

  bool want    = m_owned && m_request;
  bool allowed = safetyOutputsAllowed();
  if ( !want ) {

    m_needRelease = false;
  }
  else if ( safetyBlocked() || safetyInhibited() ) {

    m_needRelease = true;  // no automatic start when a fault, the stop latch or an inhibit ends (as the motor)
  }
  bool on = want && allowed && !m_needRelease;
  if ( on != m_on ) {

    m_on = on;
    halBrushEnable( on );  // only on change: never re-enable behind the fault ISR's back
  }
}

bool brushOn( void ) { return m_on; }
