// gfx.h – Monochrome framebuffer drawing for display drivers (PLAN §5.3.2): pixels, rectangles, 5×7 text and the
// standard display panel (four text lines and an optional bar). Layout "pages": byte = 8 vertical pixels, LSB on top.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
  kGfxCharW  = 6,  // glyph cell width in pixels at scale 1 (5 columns + 1 spacing)
  kGfxLineH  = 8,  // text line height at scale 1
  kGfxBarH   = 6,  // height of the panel bar in pixels
  kGfxLines  = 4,  // text lines of the standard panel
};

typedef struct {
  uint8_t * buf;     // width × height / 8 bytes, page-major
  uint16_t  width;
  uint16_t  height;  // multiple of 8
} gfx_fb_t;

// Bytes of a page-layout framebuffer.
size_t gfxBytes( uint16_t t_width, uint16_t t_height );

void gfxClear( const gfx_fb_t * t_fb );
void gfxPixel( const gfx_fb_t * t_fb, int t_x, int t_y, bool t_on );  // clipped
bool gfxGetPixel( const gfx_fb_t * t_fb, int t_x, int t_y );
void gfxFillRect( const gfx_fb_t * t_fb, int t_x, int t_y, int t_w, int t_h, bool t_on );

// Draws internal-form text (ASCII, 0x7F = degree sign) at t_x, t_y (top left) scaled by t_scale (1 or 2).
// Unknown characters draw as '?'. Returns the x position after the last glyph.
int gfxText( const gfx_fb_t * t_fb, int t_x, int t_y, const char * t_text, uint8_t t_scale );

// The standard panel: clears, draws t_lines (NULL entries are empty) one per 8 × t_scale pixel row, and, if t_bar
// is not NaN, a framed bar of t_bar percent (0–100) across the bottom kGfxBarH rows.
void gfxPanel( const gfx_fb_t * t_fb, const char * const t_lines[kGfxLines], uint8_t t_scale, float t_bar );

// Column bitmap of a glyph (5 bytes, LSB = top row), for tests.
const uint8_t * gfxGlyph( char t_c );
