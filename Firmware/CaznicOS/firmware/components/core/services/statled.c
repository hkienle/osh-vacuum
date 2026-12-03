// statled.c – STAT LED patterns from the clock: slow blink 1 Hz, fault code 120 ms on / 160 ms off / 120 ms on, then
// dark for the rest of 1.5 s. A node owner gets steady or 50 % duty blinking.
#include "services/statled.h"

#include "hal/hal.h"
#include "services/safety.h"

static statled_mode_t m_mode;
static bool           m_owned;
static bool           m_nodeOn;
static float          m_nodeHz;

void statledInit( void ) {

  m_mode   = STATLED_RUN;
  m_owned  = false;
  m_nodeOn = false;
  m_nodeHz = 0;
}

void statledSetMode( statled_mode_t t_mode ) { m_mode = t_mode; }

err_t statledClaim( void ) {

  if ( m_owned ) {

    return ERR_BUSY;
  }
  m_owned  = true;
  m_nodeOn = false;
  m_nodeHz = 0;
  return ERR_OK;
}

void statledRelease( void ) { m_owned = false; }

void statledSet( bool t_on, float t_blinkHz ) {

  m_nodeOn = t_on;
  m_nodeHz = t_blinkHz > 0 ? t_blinkHz : 0;
}

static bool faultPattern( uint32_t t_now ) {

  uint32_t t = t_now % 1500u;
  return t < 120u || ( t >= 280u && t < 400u );
}

static bool level( uint32_t t_now ) {

  if ( m_owned ) {

    return m_nodeOn && ( m_nodeHz <= 0 || (uint32_t)( (float)t_now * 2.0f * m_nodeHz / 1000.0f ) % 2u == 0 );
  }
  if ( STATLED_SLEEP == m_mode ) {

    return false;
  }
  if ( safetyFaults() ) {

    return faultPattern( t_now );
  }
  return STATLED_SAFE == m_mode ? t_now % 1000u < 500u : true;
}

void statledStep( void ) { halStatLed( level( halNowMs() ) ); }
