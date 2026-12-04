// leds.c – Strip frame buffer and refresh. Current estimate per pixel Σ(r+g+b)/765 · 60 mA; above the cap (1.0 A on
// battery, 0.3 A on USB) all channels are scaled by cap/estimate so the strip never trips the 5V_EXT switch.
#include "services/leds.h"

#include <string.h>

#include "caznic/limits.h"
#include "hal/hal.h"
#include "services/battery.h"
#include "services/rails.h"

typedef struct {
  uint16_t first;
  uint16_t count;
} range_t;

static uint32_t m_pix[kMaxLedPixels];    // written by the control task
static uint32_t m_shown[kMaxLedPixels];  // last frame sent (after the cap)
static uint8_t  m_grb[kMaxLedPixels * 3];
static range_t  m_ranges[kLedsMaxRanges];
static uint8_t  m_rangeCount;
static uint16_t m_length;
static uint16_t m_shownLength;
static uint16_t m_frameLen;  // pixels in the frame being written (strip length or more to wipe)
static uint16_t m_wipe;      // pixels to write once more after a range was released (they must go dark)
static uint32_t m_railGen;  // 5V_EXT generation of the last frame (the strip loses its pixels without power)
static volatile bool m_dirty;
static uint32_t m_lastFrameMs;
static bool     m_framed;
static float    m_currentMa;
static float    m_capMa;  // cap of the last frame (it changes when the battery is plugged or unplugged)
static bool     m_limited;
static uint32_t m_frames;

void ledsInit( void ) {

  memset( m_pix, 0, sizeof m_pix );
  memset( m_shown, 0, sizeof m_shown );
  m_rangeCount  = 0;
  m_length      = 0;
  m_shownLength = 0;
  m_wipe        = 0;
  m_railGen     = 0;
  m_dirty       = false;
  m_framed      = false;
  m_currentMa   = 0;
  m_capMa       = kLedsCapMa;
  m_limited     = false;
  m_frames      = 0;
}

static void updateLength( void ) {

  uint16_t len = 0;
  for ( uint8_t k = 0; k < m_rangeCount; ++k ) {

    uint16_t end = m_ranges[k].first + m_ranges[k].count;
    len          = end > len ? end : len;
  }
  m_length = len;
  m_dirty  = true;
}

err_t ledsClaim( uint16_t t_first, uint16_t t_count ) {

  if ( !t_count || t_first + t_count > kMaxLedPixels ) {

    return ERR_RANGE;
  }
  for ( uint8_t k = 0; k < m_rangeCount; ++k ) {

    if ( t_first < m_ranges[k].first + m_ranges[k].count && m_ranges[k].first < t_first + t_count ) {

      return ERR_IN_USE;
    }
  }
  if ( m_rangeCount >= kLedsMaxRanges ) {

    return ERR_BUSY;
  }
  m_ranges[m_rangeCount++] = ( range_t ){ t_first, t_count };
  if ( 1 == m_rangeCount ) {

    railsHold( RAIL_5V_EXT );
  }
  updateLength();
  return ERR_OK;
}

void ledsRelease( uint16_t t_first, uint16_t t_count ) {

  for ( uint8_t k = 0; k < m_rangeCount; ++k ) {

    if ( m_ranges[k].first == t_first && m_ranges[k].count == t_count ) {

      m_ranges[k] = m_ranges[--m_rangeCount];
      memset( &m_pix[t_first], 0, t_count * sizeof m_pix[0] );
      m_wipe = m_length > m_wipe ? m_length : m_wipe;
      if ( !m_rangeCount ) {

        railsRelease( RAIL_5V_EXT );
      }
      updateLength();
      return;
    }
  }
}

void ledsSet( uint16_t t_index, uint32_t t_rgb ) {

  if ( t_index < kMaxLedPixels && m_pix[t_index] != ( t_rgb & 0xFFFFFFu ) ) {

    m_pix[t_index] = t_rgb & 0xFFFFFFu;
    m_dirty        = true;
  }
}

static float estimateMa( const uint32_t * t_pix, uint16_t t_count ) {

  uint32_t sum = 0;
  for ( uint16_t k = 0; k < t_count; ++k ) {

    sum += ( t_pix[k] >> 16 & 0xFF ) + ( t_pix[k] >> 8 & 0xFF ) + ( t_pix[k] & 0xFF );
  }
  return (float)sum / 765.0f * kLedsPixelFullMa;
}

static uint32_t scaled( uint32_t t_rgb, float t_k ) {

  uint32_t r = (uint32_t)( ( t_rgb >> 16 & 0xFF ) * t_k ), g = (uint32_t)( ( t_rgb >> 8 & 0xFF ) * t_k );
  uint32_t b = (uint32_t)( ( t_rgb & 0xFF ) * t_k );
  return r << 16 | g << 8 | b;
}

// Current budget of the strip: lower when the board runs from USB only.
static float capMa( void ) {

  battery_t bat;
  batteryGet( &bat );
  return bat.valid && !bat.onBattery ? kLedsCapUsbMa : kLedsCapMa;
}

// Copies the frame, applies the current cap and converts to GRB.
static void buildFrame( void ) {

  halCriticalEnter();
  uint16_t n = m_length > m_wipe ? m_length : m_wipe;
  memcpy( m_shown, m_pix, n * sizeof m_pix[0] );
  m_dirty = false;
  halCriticalExit();
  float est  = estimateMa( m_shown, n );
  m_limited  = est > m_capMa;
  float k    = m_limited ? m_capMa / est : 1.0f;
  for ( uint16_t i = 0; i < n; ++i ) {

    m_shown[i]       = m_limited ? scaled( m_shown[i], k ) : m_shown[i];
    m_grb[i * 3]     = (uint8_t)( m_shown[i] >> 8 );
    m_grb[i * 3 + 1] = (uint8_t)( m_shown[i] >> 16 );
    m_grb[i * 3 + 2] = (uint8_t)m_shown[i];
  }
  m_currentMa = m_limited ? estimateMa( m_shown, n ) : est;
  m_frameLen = n;
}

void ledsStep( void ) {

  uint32_t now = halNowMs();
  if ( !railsOn( RAIL_5V_EXT ) ) {

    return;
  }
  if ( m_railGen != railsGeneration( RAIL_5V_EXT ) ) {

    m_railGen = railsGeneration( RAIL_5V_EXT );
    m_dirty   = true;
  }
  float cap = capMa();
  if ( cap != m_capMa ) {

    m_capMa = cap;
    m_dirty = true;
  }
  if ( !m_dirty || ( m_framed && now - m_lastFrameMs < kLedsMinFrameMs ) ) {

    return;
  }
  buildFrame();
  halLedsWrite( m_grb, m_frameLen );
  m_shownLength = m_length;
  m_wipe        = 0;
  m_lastFrameMs = now;
  m_framed      = true;
  m_frames++;
}

uint16_t ledsLength( void ) { return m_length; }

uint16_t ledsSnapshot( uint32_t * t_out, uint16_t t_max ) {

  uint16_t n = m_shownLength < t_max ? m_shownLength : t_max;
  memcpy( t_out, m_shown, n * sizeof m_shown[0] );
  return n;
}

float ledsCurrentMa( void ) { return m_currentMa; }

bool ledsLimited( void ) { return m_limited; }

uint32_t ledsFrameCount( void ) { return m_frames; }
