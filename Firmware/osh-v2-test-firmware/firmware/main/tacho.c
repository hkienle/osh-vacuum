// TACHO on IO16 via NPN (inverted): connector rising edge = GPIO falling edge. Counted by PCNT.
#include "tacho.h"

#include "app.h"
#include "board.h"
#include "driver/pulse_cnt.h"

static pcnt_unit_handle_t m_unit;
static uint32_t           m_total = 0;
static uint32_t           m_lastMs, m_lastTotal;
static int                m_ppr = 2;

void tachoInit( void ) {

  pcnt_unit_config_t uc = { .low_limit = -1, .high_limit = 30000 };
  ESP_ERROR_CHECK( pcnt_new_unit( &uc, &m_unit ) );
  pcnt_glitch_filter_config_t fc = { .max_glitch_ns = 1000 };
  pcnt_unit_set_glitch_filter( m_unit, &fc );
  pcnt_chan_config_t cc = { .edge_gpio_num = PIN_TACHO, .level_gpio_num = -1 };
  pcnt_channel_handle_t ch;
  ESP_ERROR_CHECK( pcnt_new_channel( m_unit, &cc, &ch ) );
  pcnt_channel_set_edge_action( ch, PCNT_CHANNEL_EDGE_ACTION_HOLD, PCNT_CHANNEL_EDGE_ACTION_INCREASE );
  pcnt_unit_enable( m_unit );
  pcnt_unit_clear_count( m_unit );
  pcnt_unit_start( m_unit );
}

static void accumulate( void ) {

  int c = 0;
  pcnt_unit_get_count( m_unit, &c );
  if ( c > 0 ) {

    pcnt_unit_clear_count( m_unit );
    m_total += (uint32_t)c;
  }
}

uint32_t tachoTotal( void ) {

  accumulate();
  return m_total;
}

void tachoPoll( void ) {

  uint32_t now = nowMs();
  if ( now - m_lastMs < 250 ) {

    return;
  }
  accumulate();
  uint32_t dt = now - m_lastMs;
  g.tachoHz   = ( m_total - m_lastTotal ) * 1000.0f / dt;
  g.rpm       = g.tachoHz * 60.0f / m_ppr;
  m_lastTotal = m_total;
  m_lastMs    = now;
}

void tachoSetPpr( int t_ppr ) {

  if ( t_ppr > 0 ) {

    m_ppr = t_ppr;
  }
}

int tachoPpr( void ) { return m_ppr; }
