// gfx.h – Monochrome framebuffer drawing for display drivers (PLAN §5.3.2): pixels, lines, rectangles, text in
// bitmap fonts drawn at their real size (services/gfx_fonts.h), big digits, icons drawn at their size
// (services/gfx_icons.h) and the standard display panel (four text lines and an optional bar). Layout "pages":
// byte = 8 vertical pixels, LSB on top. The display screens (services/screens.h) are built from these.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "services/gfx_fonts.h"
#include "services/gfx_icons.h"

enum {
  kGfxCharW  = 6,  // glyph cell width of the 5×7 font (5 columns + 1 spacing)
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
void gfxInvertRect( const gfx_fb_t * t_fb, int t_x, int t_y, int t_w, int t_h );  // clipped

// The font of a text size: 1 the 5×7 font (8-pixel lines), 2 a pixel font with 10-pixel capitals (16), 3 one with
// 15-pixel capitals (24), 4 and more one with 20-pixel capitals (32). A line is 8 × t_scale pixels high in every
// size, as it was when the 5×7 font was scaled.
const gfx_font_t * gfxFont( uint8_t t_scale );

// Draws internal-form text (UTF-8 up to U+017F; the byte 0x7F is the degree sign) at t_x, t_y (top left of the
// line box) in the font of text size t_scale. Characters without a glyph draw as '?'. Returns the x position after
// the last glyph.
int gfxText( const gfx_fb_t * t_fb, int t_x, int t_y, const char * t_text, uint8_t t_scale );
// As gfxText, in t_on (false draws dark glyphs, on an inverted row).
int gfxTextOn( const gfx_fb_t * t_fb, int t_x, int t_y, const char * t_text, uint8_t t_scale, bool t_on );
// Width of t_text in the font of t_scale, from the pen to the end of the last glyph's ink (0 for "").
int gfxTextWidth( const char * t_text, uint8_t t_scale );

// The same in a given font.
int    gfxFontTextOn( const gfx_fb_t * t_fb, int t_x, int t_y, const char * t_text, const gfx_font_t * t_font, bool t_on );
int    gfxFontTextWidth( const char * t_text, const gfx_font_t * t_font );
// Bytes of t_text (whole characters) that fit in t_w pixels.
size_t gfxFontTextFit( const char * t_text, const gfx_font_t * t_font, int t_w );

// Next code point of internal text at *t_p (0 at the end), advancing *t_p; '?' for a broken UTF-8 sequence.
uint32_t gfxNextCp( const char ** t_p );

// The standard panel: clears, draws t_lines (NULL entries are empty) one per 8 × t_scale pixel row, and, if t_bar
// is not NaN, a gfxBar of t_bar percent (0–100) across the bottom kGfxBarH rows. From text size 2 on a display
// taller than four such rows, the rows share its height and take the biggest font in which every line fits.
void gfxPanel( const gfx_fb_t * t_fb, const char * const t_lines[kGfxLines], uint8_t t_scale, float t_bar );

// Column bitmap of an ASCII glyph of the 5×7 font (5 bytes, LSB = top row), for LED matrices and tests.
const uint8_t * gfxGlyph( char t_c );

void gfxLine( const gfx_fb_t * t_fb, int t_x0, int t_y0, int t_x1, int t_y1, bool t_on );
void gfxFrame( const gfx_fb_t * t_fb, int t_x, int t_y, int t_w, int t_h, bool t_on );  // 1-pixel outline
// A rectangle with round corners of radius t_r (clamped to half the sides): filled, or its 1-pixel outline.
void gfxFillRound( const gfx_fb_t * t_fb, int t_x, int t_y, int t_w, int t_h, int t_r, bool t_on );
void gfxFrameRound( const gfx_fb_t * t_fb, int t_x, int t_y, int t_w, int t_h, int t_r, bool t_on );
// A progress bar: a rounded outline (radius t_h / 2, its inside cleared) and a rounded fill of t_pct percent
// (0–100, clamped; NaN: none) with a gap of 2 pixels (1 below 8 pixels high).
void gfxBar( const gfx_fb_t * t_fb, int t_x, int t_y, int t_w, int t_h, float t_pct );

// Big digits (Inter Bold, tabular) of the tallest size up to t_h pixels (at least 10), bottom aligned in t_h: 0–9,
// '-', '+', '.', ',', ':', '%' and ' '; any other character is drawn in the biggest text font whose capitals are no
// taller, on the same baseline. Returns the x after the text.
int gfxDigits( const gfx_fb_t * t_fb, int t_x, int t_y, const char * t_text, int t_h );
int gfxDigitsWidth( const char * t_text, int t_h );
// The height gfxDigits really draws for t_h (the digit sizes are steps).
int gfxDigitsHeight( int t_h );

enum { kGfxIconSize = 16 };  // icon size at scale 1

// Icon t_icon (gfx_icon_t, services/gfx_icons.h), 16 × t_scale pixels square, with its top left at t_x, t_y. It is
// drawn from the bitmap of that size (16, 32, 48, 64; 24 with gfxIconPx), the 64-pixel one scaled for bigger ones.
void gfxIcon( const gfx_fb_t * t_fb, int t_x, int t_y, uint8_t t_icon, uint8_t t_scale, bool t_on );
// As gfxIcon, t_px pixels square: the biggest drawn size up to t_px (at least 16).
void gfxIconPx( const gfx_fb_t * t_fb, int t_x, int t_y, uint8_t t_icon, int t_px, bool t_on );
// The size gfxIconPx really draws for t_px.
int gfxIconPxSize( int t_px );
// As gfxIconPx, its lines t_grow pixels thicker on each side (it reaches t_grow pixels past its square). A filled
// icon (a third of its square inked or more) is drawn as it is.
void gfxIconBold( const gfx_fb_t * t_fb, int t_x, int t_y, uint8_t t_icon, int t_px, int t_grow );
// As gfxIconPx, inverting the pixels under the icon (readable on a fill and beside it).
void gfxIconXor( const gfx_fb_t * t_fb, int t_x, int t_y, uint8_t t_icon, int t_px );
