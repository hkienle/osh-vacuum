// gfx.c – Framebuffer primitives and the standard display panel. Everything is clipped to the framebuffer, so
// callers may draw text longer than the display.
#include "services/gfx.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

extern const uint8_t  g_font5x7[][5];                 // font5x7.c: 0x20 … 0x7F (0x7F = degree sign)
extern const uint16_t g_gfxIcons[GFX_ICON_COUNT][16];  // icons.c

size_t gfxBytes( uint16_t t_width, uint16_t t_height ) { return (size_t)t_width * ( t_height / 8u ); }

void gfxClear( const gfx_fb_t * t_fb ) { memset( t_fb->buf, 0, gfxBytes( t_fb->width, t_fb->height ) ); }

void gfxPixel( const gfx_fb_t * t_fb, int t_x, int t_y, bool t_on ) {

  if ( t_x < 0 || t_y < 0 || t_x >= t_fb->width || t_y >= t_fb->height ) {

    return;
  }
  uint8_t * b    = &t_fb->buf[(size_t)( t_y / 8 ) * t_fb->width + (size_t)t_x];
  uint8_t   mask = (uint8_t)( 1u << ( t_y % 8 ) );
  *b             = t_on ? (uint8_t)( *b | mask ) : (uint8_t)( *b & ~mask );
}

bool gfxGetPixel( const gfx_fb_t * t_fb, int t_x, int t_y ) {

  if ( t_x < 0 || t_y < 0 || t_x >= t_fb->width || t_y >= t_fb->height ) {

    return false;
  }
  return 0 != ( t_fb->buf[(size_t)( t_y / 8 ) * t_fb->width + (size_t)t_x] & ( 1u << ( t_y % 8 ) ) );
}

void gfxFillRect( const gfx_fb_t * t_fb, int t_x, int t_y, int t_w, int t_h, bool t_on ) {

  for ( int y = t_y; y < t_y + t_h; ++y ) {

    for ( int x = t_x; x < t_x + t_w; ++x ) {

      gfxPixel( t_fb, x, y, t_on );
    }
  }
}

const uint8_t * gfxGlyph( char t_c ) {

  unsigned char c = (unsigned char)t_c;
  return g_font5x7[( c >= 0x20 && c <= 0x7F ) ? c - 0x20 : '?' - 0x20];
}

static void glyph( const gfx_fb_t * t_fb, int t_x, int t_y, char t_c, uint8_t t_scale, bool t_on ) {

  const uint8_t * cols = gfxGlyph( t_c );
  for ( int col = 0; col < 5; ++col ) {

    for ( int row = 0; row < 7; ++row ) {

      if ( cols[col] & ( 1u << row ) ) {

        gfxFillRect( t_fb, t_x + col * t_scale, t_y + row * t_scale, t_scale, t_scale, t_on );
      }
    }
  }
}

int gfxTextOn( const gfx_fb_t * t_fb, int t_x, int t_y, const char * t_text, uint8_t t_scale, bool t_on ) {

  uint8_t scale = t_scale < 1 ? 1 : t_scale;
  for ( const char * c = t_text; *c && t_x < t_fb->width; ++c ) {

    glyph( t_fb, t_x, t_y, *c, scale, t_on );
    t_x += kGfxCharW * scale;
  }
  return t_x;
}

int gfxText( const gfx_fb_t * t_fb, int t_x, int t_y, const char * t_text, uint8_t t_scale ) {

  return gfxTextOn( t_fb, t_x, t_y, t_text, t_scale, true );
}

int gfxTextWidth( const char * t_text, uint8_t t_scale ) {

  uint8_t scale = t_scale < 1 ? 1 : t_scale;
  size_t  n     = strlen( t_text );
  return n ? (int)n * kGfxCharW * scale - scale : 0;
}

enum { CLIP_LEFT = 1, CLIP_RIGHT = 2, CLIP_TOP = 4, CLIP_BOTTOM = 8 };

static int outcode( const gfx_fb_t * t_fb, int64_t t_x, int64_t t_y ) {

  return ( t_x < 0 ? CLIP_LEFT : t_x >= t_fb->width ? CLIP_RIGHT : 0 ) |
         ( t_y < 0 ? CLIP_TOP : t_y >= t_fb->height ? CLIP_BOTTOM : 0 );
}

// Cohen–Sutherland: moves the ends of a segment onto the framebuffer, so drawing it takes at most width + height steps
// whatever the coordinates; false when no part of it is on the framebuffer. A segment inside is left as it is.
static bool clipLine( const gfx_fb_t * t_fb, int * t_x0, int * t_y0, int * t_x1, int * t_y1 ) {

  int64_t x0 = *t_x0, y0 = *t_y0, x1 = *t_x1, y1 = *t_y1;
  int64_t xMax = t_fb->width - 1, yMax = t_fb->height - 1;
  for ( int round = 0; round < 8; ++round ) {  // each round puts one end on an edge; rounding may need a second

    int c0 = outcode( t_fb, x0, y0 ), c1 = outcode( t_fb, x1, y1 );
    if ( !( c0 | c1 ) ) {

      *t_x0 = (int)x0;
      *t_y0 = (int)y0;
      *t_x1 = (int)x1;
      *t_y1 = (int)y1;
      return true;
    }
    if ( c0 & c1 ) {

      return false;
    }
    int     c = c0 ? c0 : c1;
    int64_t x, y;  // the products stay below 2^63: a difference is below 2^32, a distance to an edge below 2^31
    if ( c & CLIP_TOP ) {

      x = x0 + ( x1 - x0 ) * ( 0 - y0 ) / ( y1 - y0 );
      y = 0;
    } else if ( c & CLIP_BOTTOM ) {

      x = x0 + ( x1 - x0 ) * ( yMax - y0 ) / ( y1 - y0 );
      y = yMax;
    } else if ( c & CLIP_LEFT ) {

      y = y0 + ( y1 - y0 ) * ( 0 - x0 ) / ( x1 - x0 );
      x = 0;
    } else {

      y = y0 + ( y1 - y0 ) * ( xMax - x0 ) / ( x1 - x0 );
      x = xMax;
    }
    if ( c == c0 ) {

      x0 = x;
      y0 = y;
    } else {

      x1 = x;
      y1 = y;
    }
  }
  return false;  // only grazes a corner
}

void gfxLine( const gfx_fb_t * t_fb, int t_x0, int t_y0, int t_x1, int t_y1, bool t_on ) {

  if ( !clipLine( t_fb, &t_x0, &t_y0, &t_x1, &t_y1 ) ) {

    return;
  }
  int dx = abs( t_x1 - t_x0 ), sx = t_x0 < t_x1 ? 1 : -1;
  int dy = -abs( t_y1 - t_y0 ), sy = t_y0 < t_y1 ? 1 : -1;
  int err = dx + dy;
  for ( ;; ) {

    gfxPixel( t_fb, t_x0, t_y0, t_on );
    if ( t_x0 == t_x1 && t_y0 == t_y1 ) {

      return;
    }
    int e2 = 2 * err;
    if ( e2 >= dy ) {

      err += dy;
      t_x0 += sx;
    }
    if ( e2 <= dx ) {

      err += dx;
      t_y0 += sy;
    }
  }
}

void gfxFrame( const gfx_fb_t * t_fb, int t_x, int t_y, int t_w, int t_h, bool t_on ) {

  if ( t_w <= 0 || t_h <= 0 ) {

    return;
  }
  gfxFillRect( t_fb, t_x, t_y, t_w, 1, t_on );
  gfxFillRect( t_fb, t_x, t_y + t_h - 1, t_w, 1, t_on );
  gfxFillRect( t_fb, t_x, t_y, 1, t_h, t_on );
  gfxFillRect( t_fb, t_x + t_w - 1, t_y, 1, t_h, t_on );
}

// ---------------------------------------------------------------- big digits

// Segments a–g of 0–9 as bits 0–6 (a top, b top right, c bottom right, d bottom, e bottom left, f top left, g middle).
static const uint8_t kSegments[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };

typedef struct {
  int w;       // digit width
  int stroke;  // segment thickness
  int gap;     // space after a character
} digit_metrics_t;

static digit_metrics_t digitMetrics( int t_h ) {

  int h = t_h < 10 ? 10 : t_h;
  digit_metrics_t m;
  m.stroke = h / 7 < 2 ? 2 : h / 7;
  m.w      = ( h * 11 + 10 ) / 20;
  m.gap    = m.stroke < 3 ? 2 : m.stroke - 1;
  return m;
}

static bool isDigitChar( char t_c ) { return ( t_c >= '0' && t_c <= '9' ) || t_c == '-' || t_c == '.' || t_c == ':' || t_c == ' '; }

// Scale of the 5×7 font that stands in for other characters at digit height t_h.
static uint8_t fallbackScale( int t_h ) {

  int scale = ( t_h + 3 ) / 8;
  return (uint8_t)( scale < 1 ? 1 : scale > 6 ? 6 : scale );
}

static int charWidth( char t_c, int t_h ) {

  digit_metrics_t m = digitMetrics( t_h );
  switch ( t_c ) {

    case '.':
    case ':': return m.stroke + m.gap;
    case ' ': return m.w / 2 + m.gap;
    default: break;
  }
  return isDigitChar( t_c ) ? m.w + m.gap : kGfxCharW * fallbackScale( t_h );
}

int gfxDigitsWidth( const char * t_text, int t_h ) {

  int width = 0;
  for ( const char * c = t_text; *c; ++c ) {

    width += charWidth( *c, t_h );
  }
  if ( width > 0 ) {

    width -= isDigitChar( t_text[strlen( t_text ) - 1] ) ? digitMetrics( t_h ).gap : fallbackScale( t_h );
  }
  return width;
}

static void segmentDigit( const gfx_fb_t * t_fb, int t_x, int t_y, int t_h, uint8_t t_segs ) {

  digit_metrics_t m    = digitMetrics( t_h );
  int             t    = m.stroke;
  int             w    = m.w;
  int             half = ( t_h - t ) / 2;
  if ( t_segs & 0x01 ) gfxFillRect( t_fb, t_x + 1, t_y, w - 2, t, true );                      // a
  if ( t_segs & 0x02 ) gfxFillRect( t_fb, t_x + w - t, t_y + 1, t, half + t - 1, true );       // b
  if ( t_segs & 0x04 ) gfxFillRect( t_fb, t_x + w - t, t_y + half, t, t_h - half - 1, true );  // c
  if ( t_segs & 0x08 ) gfxFillRect( t_fb, t_x + 1, t_y + t_h - t, w - 2, t, true );            // d
  if ( t_segs & 0x10 ) gfxFillRect( t_fb, t_x, t_y + half, t, t_h - half - 1, true );          // e
  if ( t_segs & 0x20 ) gfxFillRect( t_fb, t_x, t_y + 1, t, half + t - 1, true );               // f
  if ( t_segs & 0x40 ) gfxFillRect( t_fb, t_x + 1, t_y + half, w - 2, t, true );               // g
}

int gfxDigits( const gfx_fb_t * t_fb, int t_x, int t_y, const char * t_text, int t_h ) {

  int             h = t_h < 10 ? 10 : t_h;
  digit_metrics_t m = digitMetrics( h );
  for ( const char * c = t_text; *c && t_x < t_fb->width; ++c ) {

    if ( *c >= '0' && *c <= '9' ) {

      segmentDigit( t_fb, t_x, t_y, h, kSegments[*c - '0'] );
    } else if ( *c == '-' ) {

      segmentDigit( t_fb, t_x, t_y, h, 0x40 );
    } else if ( *c == '.' ) {

      gfxFillRect( t_fb, t_x, t_y + h - m.stroke, m.stroke, m.stroke, true );
    } else if ( *c == ':' ) {

      gfxFillRect( t_fb, t_x, t_y + h / 4, m.stroke, m.stroke, true );
      gfxFillRect( t_fb, t_x, t_y + ( h * 3 ) / 4 - m.stroke, m.stroke, m.stroke, true );
    } else if ( *c != ' ' ) {

      uint8_t scale = fallbackScale( h );
      glyph( t_fb, t_x, t_y + h - 7 * scale, *c, scale, true );
    }
    t_x += charWidth( *c, h );
  }
  return t_x;
}

// ---------------------------------------------------------------- icons

void gfxIcon( const gfx_fb_t * t_fb, int t_x, int t_y, uint8_t t_icon, uint8_t t_scale, bool t_on ) {

  if ( t_icon >= GFX_ICON_COUNT ) {

    return;
  }
  uint8_t scale = t_scale < 1 ? 1 : t_scale;
  for ( int row = 0; row < kGfxIconSize; ++row ) {

    uint16_t bits = g_gfxIcons[t_icon][row];
    for ( int col = 0; col < kGfxIconSize; ++col ) {

      if ( bits & ( 0x8000u >> col ) ) {

        gfxFillRect( t_fb, t_x + col * scale, t_y + row * scale, scale, scale, t_on );
      }
    }
  }
}

void gfxPanel( const gfx_fb_t * t_fb, const char * const t_lines[kGfxLines], uint8_t t_scale, float t_bar ) {

  uint8_t scale = t_scale < 1 ? 1 : t_scale;
  gfxClear( t_fb );
  for ( int k = 0; k < kGfxLines; ++k ) {

    if ( t_lines[k] ) {

      gfxText( t_fb, 0, k * kGfxLineH * scale, t_lines[k], scale );
    }
  }
  if ( isnan( t_bar ) ) {

    return;
  }
  float pct  = t_bar < 0 ? 0 : t_bar > 100 ? 100 : t_bar;
  int   top  = t_fb->height - kGfxBarH;
  int   fill = (int)lroundf( pct / 100.0f * (float)( t_fb->width - 4 ) );
  gfxFillRect( t_fb, 0, top, t_fb->width, kGfxBarH, false );
  gfxFillRect( t_fb, 0, top, t_fb->width, 1, true );  // frame
  gfxFillRect( t_fb, 0, top + kGfxBarH - 1, t_fb->width, 1, true );
  gfxFillRect( t_fb, 0, top, 1, kGfxBarH, true );
  gfxFillRect( t_fb, t_fb->width - 1, top, 1, kGfxBarH, true );
  gfxFillRect( t_fb, 2, top + 2, fill, kGfxBarH - 4, true );
}

void gfxIconXor( const gfx_fb_t * t_fb, int t_x, int t_y, uint8_t t_icon, uint8_t t_scale ) {

  if ( t_icon >= GFX_ICON_COUNT ) {

    return;
  }
  uint8_t scale = t_scale < 1 ? 1 : t_scale;
  for ( int row = 0; row < kGfxIconSize * scale; ++row ) {

    uint16_t bits = g_gfxIcons[t_icon][row / scale];
    for ( int col = 0; col < kGfxIconSize * scale; ++col ) {

      if ( bits & ( 0x8000u >> ( col / scale ) ) ) {

        gfxPixel( t_fb, t_x + col, t_y + row, !gfxGetPixel( t_fb, t_x + col, t_y + row ) );
      }
    }
  }
}
