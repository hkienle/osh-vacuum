#include "leds.h"

#include <string.h>

#include "app.h"
#include "board.h"
#include "led_strip.h"

#define MAX_LEDS 64

static led_strip_handle_t m_strip;
static int                m_n      = 15;
static int                m_bright = 30;
static char               m_mode[12] = "off";
static uint32_t           m_px[MAX_LEDS];
static uint32_t           m_t0, m_last;

static void show( void ) {

  for ( int k = 0; k < MAX_LEDS; ++k ) {

    uint32_t c = k < m_n ? m_px[k] : 0;
    uint32_t r = ( ( c >> 16 ) & 0xFF ) * m_bright / 100;
    uint32_t gg = ( ( c >> 8 ) & 0xFF ) * m_bright / 100;
    uint32_t b = ( c & 0xFF ) * m_bright / 100;
    led_strip_set_pixel( m_strip, k, r, gg, b );
  }
  led_strip_refresh( m_strip );
}

static void fill( uint32_t t_c ) {

  for ( int k = 0; k < MAX_LEDS; ++k ) {

    m_px[k] = k < m_n ? t_c : 0;
  }
}

static uint32_t hsv( uint32_t t_h ) {

  t_h %= 1536;
  uint8_t x = t_h & 0xFF;
  switch ( t_h >> 8 ) {

  case 0:  return 0xFF0000 | ( x << 8 );
  case 1:  return ( ( 255 - x ) << 16 ) | 0x00FF00;
  case 2:  return 0x00FF00 | x;
  case 3:  return ( ( 255 - x ) << 8 ) | 0x0000FF;
  case 4:  return ( x << 16 ) | 0x0000FF;
  default: return 0xFF0000 | ( 255 - x );
  }
}

void ledsInit( void ) {

  led_strip_config_t sc = {
    .strip_gpio_num = PIN_WS2812,
    .max_leds       = MAX_LEDS,
    .led_model      = LED_MODEL_WS2812,
    .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
  };
  led_strip_rmt_config_t rc = { .resolution_hz = 10 * 1000 * 1000 };
  ESP_ERROR_CHECK( led_strip_new_rmt_device( &sc, &rc, &m_strip ) );
  memset( m_px, 0, sizeof m_px );
  show();
}

int          ledsCount( void ) { return m_n; }
int          ledsBright( void ) { return m_bright; }
const char * ledsMode( void ) { return m_mode; }

bool ledsCmd( const char * t_mode, int t_n, int t_bright, uint32_t t_rgb, int t_idx, char * t_err ) {

  if ( t_n > 0 ) {

    if ( t_n > MAX_LEDS ) {

      strcpy( t_err, "n max 64" );
      return false;
    }
    m_n = t_n;
  }
  if ( t_bright >= 0 ) {

    m_bright = t_bright > 100 ? 100 : t_bright;
  }
  if ( t_mode && *t_mode ) {

    if ( 0 == strcmp( t_mode, "px" ) ) {

      if ( t_idx < 0 || t_idx >= m_n ) {

        strcpy( t_err, "i out of range" );
        return false;
      }
      if ( strcmp( m_mode, "px" ) && strcmp( m_mode, "fill" ) ) {

        fill( 0 );
      }
      m_px[t_idx] = t_rgb;
      strcpy( m_mode, "px" );
    }
    else if ( 0 == strcmp( t_mode, "fill" ) ) {

      fill( t_rgb );
      strcpy( m_mode, "fill" );
    }
    else if ( 0 == strcmp( t_mode, "off" ) ) {

      fill( 0 );
      strcpy( m_mode, "off" );
    }
    else if ( !strcmp( t_mode, "chase" ) || !strcmp( t_mode, "rainbow" ) || !strcmp( t_mode, "test" ) ) {

      strncpy( m_mode, t_mode, sizeof m_mode - 1 );
      m_t0 = nowMs();
    }
    else {

      strcpy( t_err, "mode: off|fill|px|chase|rainbow|test" );
      return false;
    }
  }
  show();
  return true;
}

void ledsShowLevel( int t_stage, int t_stages, int t_socPct ) {

  strcpy( m_mode, "vac" );
  fill( 0 );
  int lit = t_stages > 0 ? ( t_stage * m_n + t_stages - 1 ) / t_stages : 0;
  for ( int k = 0; k < lit && k < m_n; ++k ) {

    m_px[k] = 0x0060FF;
  }
  if ( t_socPct >= 0 && m_n > 0 ) {

    m_px[m_n - 1] = t_socPct > 50 ? 0x00FF00 : t_socPct > 20 ? 0xFFA000 : 0xFF0000;
  }
  show();
}

void ledsPoll( void ) {

  uint32_t now = nowMs();
  if ( now - m_last < 40 ) {

    return;
  }
  m_last     = now;
  uint32_t t = now - m_t0;
  if ( 0 == strcmp( m_mode, "chase" ) ) {

    fill( 0 );
    m_px[( t / 100 ) % m_n] = 0xFFFFFF;
    show();
  }
  else if ( 0 == strcmp( m_mode, "rainbow" ) ) {

    for ( int k = 0; k < m_n; ++k ) {

      m_px[k] = hsv( t / 4 + k * 1536 / m_n );
    }
    show();
  }
  else if ( 0 == strcmp( m_mode, "test" ) ) {

    static const uint32_t seq[] = { 0xFF0000, 0x00FF00, 0x0000FF, 0xFFFFFF };
    uint32_t step = t / 1000;
    if ( step >= 4 ) {

      fill( 0 );
      strcpy( m_mode, "off" );
    }
    else {

      fill( seq[step] );
    }
    show();
  }
}
