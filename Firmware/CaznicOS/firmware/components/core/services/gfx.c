// gfx.c – Framebuffer primitives and the standard display panel. Everything is clipped to the framebuffer, so
// callers may draw text longer than the display.
#include "services/gfx.h"

#include <math.h>
#include <string.h>

extern const uint8_t g_font5x7[][5];  // font5x7.c: 0x20 … 0x7F (0x7F = degree sign)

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

static void glyph( const gfx_fb_t * t_fb, int t_x, int t_y, char t_c, uint8_t t_scale ) {

  const uint8_t * cols = gfxGlyph( t_c );
  for ( int col = 0; col < 5; ++col ) {

    for ( int row = 0; row < 7; ++row ) {

      if ( cols[col] & ( 1u << row ) ) {

        gfxFillRect( t_fb, t_x + col * t_scale, t_y + row * t_scale, t_scale, t_scale, true );
      }
    }
  }
}

int gfxText( const gfx_fb_t * t_fb, int t_x, int t_y, const char * t_text, uint8_t t_scale ) {

  uint8_t scale = t_scale < 1 ? 1 : t_scale;
  for ( const char * c = t_text; *c && t_x < t_fb->width; ++c ) {

    glyph( t_fb, t_x, t_y, *c, scale );
    t_x += kGfxCharW * scale;
  }
  return t_x;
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
