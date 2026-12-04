#include "buttons.h"

#include "app.h"
#include "board.h"
#include "driver/gpio.h"
#include "proto.h"

static const int    kPin[BTN_COUNT]  = { PIN_BTN_TRIG, PIN_BTN_PLUS, PIN_BTN_MINUS, PIN_BOOT };
static const char * kName[BTN_COUNT] = { "trig", "plus", "minus", "boot" };
static bool         m_state[BTN_COUNT], m_raw[BTN_COUNT], m_pressEvt[BTN_COUNT], m_relEvt[BTN_COUNT];
static uint32_t     m_since[BTN_COUNT], m_downAt[BTN_COUNT];
static unsigned     m_count[BTN_COUNT], m_bounce[BTN_COUNT];

void buttonsInit( void ) {

  for ( int k = 0; k < BTN_COUNT; ++k ) {

    gpio_reset_pin( kPin[k] );
    gpio_set_direction( kPin[k], GPIO_MODE_INPUT );  // external 10k pull-ups
  }
}

void buttonsPoll( void ) {

  uint32_t now = nowMs();
  for ( int k = 0; k < BTN_COUNT; ++k ) {

    bool raw = 0 == gpio_get_level( kPin[k] );
    if ( raw != m_raw[k] ) {

      m_raw[k]   = raw;
      m_since[k] = now;
      m_bounce[k]++;
    }
    if ( raw != m_state[k] && now - m_since[k] >= 20 ) {

      m_state[k] = raw;
      cJSON * e  = cJSON_CreateObject();
      cJSON_AddStringToObject( e, "name", kName[k] );
      cJSON_AddBoolToObject( e, "down", raw );
      if ( raw ) {

        m_count[k]++;
        m_downAt[k]   = now;
        m_pressEvt[k] = true;
      }
      else {

        cJSON_AddNumberToObject( e, "held_ms", now - m_downAt[k] );
        m_relEvt[k] = true;
      }
      cJSON_AddNumberToObject( e, "n", m_count[k] );
      cJSON_AddNumberToObject( e, "bounce", m_bounce[k] );
      emitEvt( "btn", e );
    }
  }
}

bool         buttonsDown( btn_t t_b ) { return m_state[t_b]; }
unsigned     buttonsCount( btn_t t_b ) { return m_count[t_b]; }
const char * buttonsName( btn_t t_b ) { return kName[t_b]; }

bool buttonsPressed( btn_t t_b ) {

  bool e          = m_pressEvt[t_b];
  m_pressEvt[t_b] = false;
  return e;
}

bool buttonsReleased( btn_t t_b ) {

  bool e        = m_relEvt[t_b];
  m_relEvt[t_b] = false;
  return e;
}
