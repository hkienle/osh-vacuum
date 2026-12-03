// hal_leds.c – The WS2812 strip on J60 (IO41, RMT). Writes pixels exactly as given: brightness and the current cap
// are applied by the core's LED service (PLAN §3.8 c).
//
// The RMT driver always sends its whole pixel buffer, so the buffer is sized to the strip the core writes (15 pixels
// take 0.5 ms on the wire, 256 would take 7.7 ms). A different length re-creates the driver, which happens only when a
// configuration changes the LED node.
#include <stdint.h>

#include "board.h"
#include "caznic/limits.h"
#include "hal/hal.h"
#include "led_strip.h"
#include "port.h"

enum { kRmtResolutionHz = 10 * 1000 * 1000 };  // 0.1 µs per tick, enough for the WS2812 timing

static led_strip_handle_t m_strip  = NULL;
static size_t             m_length = 0;  // pixels the driver buffer holds

static bool stripCreate( size_t t_length ) {

  led_strip_config_t sc = {
    .strip_gpio_num         = PIN_WS2812,
    .max_leds               = (uint32_t)t_length,
    .led_model              = LED_MODEL_WS2812,
    .color_component_format = LED_STRIP_COLOR_COMPONENT_FMT_GRB,
  };
  led_strip_rmt_config_t rc = { .resolution_hz = kRmtResolutionHz };
  if ( ESP_OK != led_strip_new_rmt_device( &sc, &rc, &m_strip ) ) {

    m_strip  = NULL;
    m_length = 0;
    return false;
  }
  m_length = t_length;
  return true;
}

// A shorter strip first darkens the pixels it gives up, while the old driver still reaches them.
static bool stripResize( size_t t_length ) {

  if ( m_strip ) {

    if ( t_length < m_length ) {

      led_strip_clear( m_strip );
    }
    led_strip_del( m_strip );
    m_strip = NULL;
  }
  return stripCreate( t_length );
}

void portLedsInit( void ) {

  if ( stripCreate( kMaxLedPixels ) ) {

    led_strip_clear( m_strip );  // whatever the strip latched at power-up goes dark
  }
}

// t_grb holds t_count pixels in wire order (G, R, B); no pixels at all darkens the strip.
void halLedsWrite( const uint8_t * t_grb, size_t t_count ) {

  if ( t_count > kMaxLedPixels ) {

    t_count = kMaxLedPixels;
  }
  if ( 0 == t_count ) {

    if ( m_strip ) {

      led_strip_clear( m_strip );
    }
    return;
  }
  if ( t_count != m_length && !stripResize( t_count ) ) {

    return;
  }
  for ( size_t k = 0; k < t_count; ++k ) {

    const uint8_t * px = t_grb + 3 * k;
    led_strip_set_pixel( m_strip, (uint32_t)k, px[1], px[0], px[2] );  // the driver takes red, green, blue
  }
  led_strip_refresh( m_strip );
}
