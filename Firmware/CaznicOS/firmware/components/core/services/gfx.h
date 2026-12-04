// gfx.h – Monochrome framebuffer drawing for display drivers (PLAN §5.3.2): pixels, lines, rectangles, 5×7 text,
// big digits of any height, 16×16 icons and the standard display panel (four text lines and an optional bar). Layout
// "pages": byte = 8 vertical pixels, LSB on top. The display screens (services/screens.h) are built from these.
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

// As gfxText, in t_on (false draws dark glyphs, on an inverted row).
int gfxTextOn( const gfx_fb_t * t_fb, int t_x, int t_y, const char * t_text, uint8_t t_scale, bool t_on );
// Width of t_text at t_scale without the spacing after the last glyph (0 for "").
int gfxTextWidth( const char * t_text, uint8_t t_scale );

void gfxLine( const gfx_fb_t * t_fb, int t_x0, int t_y0, int t_x1, int t_y1, bool t_on );
void gfxFrame( const gfx_fb_t * t_fb, int t_x, int t_y, int t_w, int t_h, bool t_on );  // 1-pixel outline

// Big digits t_h pixels high (at least 10): 0–9, '-', '.', ':' and ' ' in a bold square style; any other character
// is drawn in the 5×7 font, scaled to about the same height and aligned at the bottom. Returns the x after the text.
int gfxDigits( const gfx_fb_t * t_fb, int t_x, int t_y, const char * t_text, int t_h );
int gfxDigitsWidth( const char * t_text, int t_h );

typedef enum {
  GFX_ICON_BATTERY = 0,
  GFX_ICON_TEMPERATURE,
  GFX_ICON_WARNING,
  GFX_ICON_FAN,
  GFX_ICON_LIGHT,
  GFX_ICON_CHECK,
  GFX_ICON_LOCK,
  GFX_ICON_BOLT,  // the charging mark of the Battery screen
  GFX_ICON_COUNT
} gfx_icon_t;

enum { kGfxIconSize = 16 };

// A 16×16 icon scaled by t_scale with its top left at t_x, t_y.
void gfxIcon( const gfx_fb_t * t_fb, int t_x, int t_y, uint8_t t_icon, uint8_t t_scale, bool t_on );
// As gfxIcon, inverting the pixels under the icon (readable on a fill and beside it).
void gfxIconXor( const gfx_fb_t * t_fb, int t_x, int t_y, uint8_t t_icon, uint8_t t_scale );
