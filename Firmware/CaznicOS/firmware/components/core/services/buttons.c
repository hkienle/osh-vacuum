// buttons.c – Debounce by stability time: the raw level (electrical OR virtual) must differ from the debounced state
// for kButtonDebounceMs before the state follows. Virtual presses skip nothing; they are debounced like real ones.
#include "services/buttons.h"

#include <string.h>

#include "base/events.h"

typedef struct {
  bool     down;          // debounced
  bool     virt;          // virtual press active
  bool     virtDown;      // the last change came from a virtual press only
  uint32_t virtUntilMs;
  uint32_t wakeUntilMs;   // wake press: kept down until then
  bool     wake;
  bool     changing;
  uint32_t changeSinceMs;
} button_t;

static button_t m_btn[BTN_COUNT];
static uint32_t m_lastChangeMs;
static bool     m_owned;  // the device menu has the buttons

static const char * const kNames[BTN_COUNT] = { "trig", "plus", "minus", "boot" };

static bool due( uint32_t t_now, uint32_t t_at ) { return (int32_t)( t_now - t_at ) >= 0; }

void buttonsInit( void ) {

  memset( m_btn, 0, sizeof m_btn );
  m_lastChangeMs = halNowMs();
  m_owned        = false;
}

static void setDown( hal_button_t t_btn, bool t_down, bool t_virtual, uint32_t t_now ) {

  m_btn[t_btn].down     = t_down;
  m_btn[t_btn].virtDown = t_virtual;
  m_lastChangeMs        = t_now;
  eventsPost( EVT_BUTTON, kNames[t_btn], NULL, t_down, t_virtual );
}

static void stepOne( hal_button_t t_btn, uint32_t t_now ) {

  button_t * b = &m_btn[t_btn];
  if ( b->virt && due( t_now, b->virtUntilMs ) ) {

    b->virt = false;
  }
  if ( b->wake && due( t_now, b->wakeUntilMs ) ) {

    b->wake = false;
  }
  bool hw  = halButtonRaw( t_btn );
  bool raw = hw || b->virt || b->wake;
  if ( raw == b->down ) {

    b->changing = false;
    return;
  }
  if ( !b->changing ) {

    b->changing      = true;
    b->changeSinceMs = t_now;
  }
  if ( t_now - b->changeSinceMs + 10u >= kButtonDebounceMs ) {  // two samples 10 ms apart = 20 ms stable

    b->changing = false;
    setDown( t_btn, raw, raw && !hw, t_now );
  }
}

void buttonsStep( void ) {

  uint32_t now = halNowMs();
  for ( int k = 0; k < BTN_COUNT; ++k ) {

    stepOne( (hal_button_t)k, now );
  }
}

bool buttonDown( hal_button_t t_btn ) { return t_btn < BTN_COUNT && m_btn[t_btn].down; }

bool buttonGraphDown( hal_button_t t_btn ) { return !m_owned && buttonDown( t_btn ); }

void buttonsSetOwned( bool t_owned ) { m_owned = t_owned; }

err_t buttonsVirtual( hal_button_t t_btn, bool t_down ) {

  if ( t_btn >= BTN_COUNT ) {

    return ERR_BAD_ARGS;
  }
  halCriticalEnter();
  m_btn[t_btn].virt        = t_down;
  m_btn[t_btn].virtUntilMs = halNowMs() + kButtonVirtualMs;
  halCriticalExit();
  return ERR_OK;
}

void buttonsVirtualClear( void ) {

  halCriticalEnter();
  for ( int k = 0; k < BTN_COUNT; ++k ) {

    m_btn[k].virt = false;
  }
  halCriticalExit();
}

void buttonsWake( hal_button_t t_btn ) {

  if ( t_btn >= BTN_COUNT ) {

    return;
  }
  uint32_t now             = halNowMs();
  m_btn[t_btn].wake        = true;
  m_btn[t_btn].wakeUntilMs = now + kButtonWakeMs;
  setDown( t_btn, true, false, now );
}

uint32_t buttonsLastChangeMs( void ) { return m_lastChangeMs; }

const char * buttonName( hal_button_t t_btn ) { return t_btn < BTN_COUNT ? kNames[t_btn] : "?"; }

bool buttonParse( const char * t_name, hal_button_t * t_out ) {

  for ( int k = 0; t_name && k < BTN_COUNT; ++k ) {

    if ( 0 == strcmp( kNames[k], t_name ) ) {

      *t_out = (hal_button_t)k;
      return true;
    }
  }
  return false;
}
