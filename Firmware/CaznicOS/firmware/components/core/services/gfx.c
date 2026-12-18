// gfx.c – Framebuffer primitives and the standard display panel. Everything is clipped to the framebuffer, so
// callers may draw text longer than the display.
#include "services/gfx.h"
#include "services/gfx_fonts.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

extern const uint8_t  g_font5x7[][5];                 // font5x7.c: 0x20 … 0x7F (0x7F = degree sign)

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

void gfxInvertRect( const gfx_fb_t * t_fb, int t_x, int t_y, int t_w, int t_h ) {

  for ( int y = t_y; y < t_y + t_h; ++y ) {

    for ( int x = t_x; x < t_x + t_w; ++x ) {

      gfxPixel( t_fb, x, y, !gfxGetPixel( t_fb, x, y ) );
    }
  }
}

const uint8_t * gfxGlyph( char t_c ) {

  unsigned char c = (unsigned char)t_c;
  return g_font5x7[( c >= 0x20 && c <= 0x7F ) ? c - 0x20 : '?' - 0x20];
}

// ---------------------------------------------------------------- text

uint32_t gfxNextCp( const char ** t_p ) {

  const unsigned char * s = (const unsigned char *)*t_p;
  unsigned char         c = *s;
  if ( !c ) {

    return 0;
  }
  if ( c < 0x80 ) {

    *t_p += 1;
    return c == 0x7F ? 0xB0 : c;  // the internal one-byte degree sign
  }
  int      more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
  uint32_t cp   = c & ( 0x3Fu >> more );
  int      k    = 1;
  for ( ; k <= more && ( s[k] & 0xC0 ) == 0x80; ++k ) {

    cp = ( cp << 6 ) | ( s[k] & 0x3Fu );
  }
  if ( !more || k <= more ) {  // a stray continuation byte or a cut sequence

    while ( ( s[k] & 0xC0 ) == 0x80 ) {

      ++k;
    }
    cp = '?';
  }
  *t_p += k;
  return cp;
}

static const gfx_glyph_t * findGlyph( const gfx_font_t * t_font, uint32_t t_cp ) {

  int lo = 0, hi = t_font->count - 1;
  while ( lo <= hi ) {

    int mid = ( lo + hi ) / 2;
    if ( t_font->glyphs[mid].cp == t_cp ) {

      return &t_font->glyphs[mid];
    }
    if ( t_font->glyphs[mid].cp < t_cp ) {

      lo = mid + 1;
    } else {

      hi = mid - 1;
    }
  }
  return NULL;
}

static const gfx_glyph_t * glyphOf( const gfx_font_t * t_font, uint32_t t_cp ) {

  const gfx_glyph_t * g = findGlyph( t_font, t_cp == 0xA0 ? ' ' : t_cp );
  return g ? g : findGlyph( t_font, '?' );
}

static uint8_t kernBase( uint32_t t_cp ) {

  return t_cp < 0x80 ? (uint8_t)t_cp : t_cp >= 0xC0 && t_cp < 0x180 ? g_gfxKernBase[t_cp - 0xC0] : 0;
}

static int kerning( const gfx_font_t * t_font, uint32_t t_left, uint32_t t_right ) {

  uint8_t a = kernBase( t_left ), b = kernBase( t_right );
  if ( !t_font->kernCount || !a || !b ) {

    return 0;
  }
  int lo = 0, hi = t_font->kernCount - 1;
  while ( lo <= hi ) {

    int                mid = ( lo + hi ) / 2;
    const gfx_kern_t * k   = &t_font->kern[mid];
    int                cmp = k->left != a ? k->left - a : k->right - b;
    if ( !cmp ) {

      return k->dx;
    }
    if ( cmp < 0 ) {

      lo = mid + 1;
    } else {

      hi = mid - 1;
    }
  }
  return 0;
}

static void drawGlyph( const gfx_fb_t * t_fb, int t_x, int t_y, const gfx_font_t * t_font, const gfx_glyph_t * t_g,
                       bool t_on ) {

  const uint8_t * bits = t_font->bits + t_g->bits;
  int             x0 = t_x + t_g->x, y0 = t_y + t_g->y;
  if ( x0 >= t_fb->width || y0 >= t_fb->height || x0 + t_g->w <= 0 || y0 + t_g->h <= 0 ) {

    return;
  }
  uint32_t n = 0;
  for ( int row = 0; row < t_g->h; ++row ) {

    for ( int col = 0; col < t_g->w; ++col, ++n ) {

      if ( bits[n >> 3] & ( 0x80u >> ( n & 7 ) ) ) {

        gfxPixel( t_fb, x0 + col, y0 + row, t_on );
      }
    }
  }
}

const gfx_font_t * gfxFont( uint8_t t_scale ) {

  switch ( t_scale ) {

    case 0:
    case 1: return &g_gfxFontSmall;
    case 2: return &g_gfxFontM;
    case 3: return &g_gfxFontL;
    default: return &g_gfxFontXL;
  }
}

int gfxFontTextOn( const gfx_fb_t * t_fb, int t_x, int t_y, const char * t_text, const gfx_font_t * t_font, bool t_on ) {

  uint32_t prev = 0;
  for ( const char * p = t_text; *p && t_x < t_fb->width; ) {

    uint32_t cp = gfxNextCp( &p );
    t_x += kerning( t_font, prev, cp );
    const gfx_glyph_t * g = glyphOf( t_font, cp );
    if ( g ) {

      drawGlyph( t_fb, t_x, t_y, t_font, g, t_on );
      t_x += g->adv;
    }
    prev = cp;
  }
  return t_x;
}

int gfxFontTextWidth( const char * t_text, const gfx_font_t * t_font ) {

  int                 x = 0, end = 0;
  uint32_t            prev = 0;
  for ( const char * p = t_text; *p; ) {

    uint32_t cp = gfxNextCp( &p );
    x += kerning( t_font, prev, cp );
    const gfx_glyph_t * g = glyphOf( t_font, cp );
    if ( g ) {

      // The ink of the last glyph ends the text (a space keeps the old cell: its advance less one).
      end = g->w ? x + g->x + g->w : x + g->adv - 1;
      x += g->adv;
    }
    prev = cp;
  }
  return end > 0 ? end : 0;
}

size_t gfxFontTextFit( const char * t_text, const gfx_font_t * t_font, int t_w ) {

  size_t fit = 0;
  char   buf[4 * 64 + 1];
  for ( const char * p = t_text; *p; ) {

    gfxNextCp( &p );
    size_t n = (size_t)( p - t_text );
    if ( n >= sizeof buf ) {

      break;
    }
    memcpy( buf, t_text, n );
    buf[n] = '\0';
    if ( gfxFontTextWidth( buf, t_font ) > t_w ) {

      break;
    }
    fit = n;
  }
  return fit;
}

int gfxTextOn( const gfx_fb_t * t_fb, int t_x, int t_y, const char * t_text, uint8_t t_scale, bool t_on ) {

  return gfxFontTextOn( t_fb, t_x, t_y, t_text, gfxFont( t_scale ), t_on );
}

int gfxText( const gfx_fb_t * t_fb, int t_x, int t_y, const char * t_text, uint8_t t_scale ) {

  return gfxTextOn( t_fb, t_x, t_y, t_text, t_scale, true );
}

int gfxTextWidth( const char * t_text, uint8_t t_scale ) { return gfxFontTextWidth( t_text, gfxFont( t_scale ) ); }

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

// ---------------------------------------------------------------- rounded shapes and bars

// Pixels the row t_row of a t_w × t_h rectangle with corner radius t_r is inset at each end.
static int roundInset( int t_h, int t_r, int t_row ) {

  int d = t_row < t_r ? t_r - t_row : t_row >= t_h - t_r ? t_row - ( t_h - t_r - 1 ) : 0;
  if ( d <= 0 ) {

    return 0;
  }
  double dy = (double)d - 0.5;
  return (int)lround( (double)t_r - sqrt( (double)t_r * t_r - dy * dy ) );
}

static int clampRadius( int t_w, int t_h, int t_r ) {

  int r = t_r < 0 ? 0 : t_r;
  r     = r > t_w / 2 ? t_w / 2 : r;
  return r > t_h / 2 ? t_h / 2 : r;
}

void gfxFillRound( const gfx_fb_t * t_fb, int t_x, int t_y, int t_w, int t_h, int t_r, bool t_on ) {

  int r = clampRadius( t_w, t_h, t_r );
  for ( int row = 0; row < t_h; ++row ) {

    int in = roundInset( t_h, r, row );
    gfxFillRect( t_fb, t_x + in, t_y + row, t_w - 2 * in, 1, t_on );
  }
}

void gfxFrameRound( const gfx_fb_t * t_fb, int t_x, int t_y, int t_w, int t_h, int t_r, bool t_on ) {

  int r  = clampRadius( t_w, t_h, t_r );
  int ri = clampRadius( t_w - 2, t_h - 2, r - 1 );
  for ( int row = 0; row < t_h; ++row ) {

    int in = roundInset( t_h, r, row );
    if ( row == 0 || row == t_h - 1 ) {

      gfxFillRect( t_fb, t_x + in, t_y + row, t_w - 2 * in, 1, t_on );
      continue;
    }
    int inner = 1 + roundInset( t_h - 2, ri, row - 1 );  // where the inside starts
    int run   = inner - in > 1 ? inner - in : 1;           // the outline reaches the inside: no gaps on curves
    gfxFillRect( t_fb, t_x + in, t_y + row, run, 1, t_on );
    gfxFillRect( t_fb, t_x + t_w - in - run, t_y + row, run, 1, t_on );
  }
}

void gfxBar( const gfx_fb_t * t_fb, int t_x, int t_y, int t_w, int t_h, float t_pct ) {

  gfxFillRound( t_fb, t_x, t_y, t_w, t_h, t_h / 2, false );
  gfxFrameRound( t_fb, t_x, t_y, t_w, t_h, t_h / 2, true );
  if ( isnan( t_pct ) ) {

    return;
  }
  int   m    = t_h >= 8 ? 2 : 1;  // the gap between frame and fill
  int   ih   = t_h - 2 * m;
  float pct  = t_pct < 0 ? 0 : t_pct > 100 ? 100 : t_pct;
  int   fill = (int)lroundf( pct / 100.0f * (float)( t_w - 2 * m ) );
  if ( fill > 0 && ih > 0 ) {

    gfxFillRound( t_fb, t_x + m, t_y + m, fill, ih, ih / 2, true );
  }
}

// ---------------------------------------------------------------- big digits

// The tallest digit font of at most t_h pixels (the smallest when none is that small).
static const gfx_font_t * digitFont( int t_h ) {

  const gfx_font_t * f = g_gfxDigitFonts[0];
  for ( uint8_t k = 0; k < g_gfxDigitFontCount; ++k ) {

    if ( g_gfxDigitFonts[k]->capH <= t_h ) {

      f = g_gfxDigitFonts[k];
    }
  }
  return f;
}

// The text font that stands in for other characters beside digits t_h high: the biggest whose capitals fit.
static const gfx_font_t * fallbackFont( int t_h ) {

  const gfx_font_t * fonts[] = { &g_gfxFontSmall, &g_gfxFontM, &g_gfxFontL, &g_gfxFontXL };
  const gfx_font_t * f       = fonts[0];
  for ( size_t k = 1; k < sizeof fonts / sizeof fonts[0]; ++k ) {

    if ( fonts[k]->capH <= t_h ) {

      f = fonts[k];
    }
  }
  return f;
}

int gfxDigitsHeight( int t_h ) { return digitFont( t_h )->capH; }

// Draws (t_fb not NULL) or measures t_text in big digits with the baseline at t_y + height; returns the width
// without the spacing after the last character.
static int digits( const gfx_fb_t * t_fb, int t_x, int t_y, const char * t_text, int t_h ) {

  const gfx_font_t * df = digitFont( t_h );
  const gfx_font_t * tf = fallbackFont( df->capH );
  int                x = t_x, end = t_x;
  for ( const char * p = t_text; *p; ) {

    uint32_t            cp   = gfxNextCp( &p );
    const gfx_font_t *  font = df;
    const gfx_glyph_t * g    = findGlyph( df, cp );
    if ( !g ) {

      font = tf;
      g    = glyphOf( tf, cp );
    }
    if ( !g ) {

      continue;
    }
    int y = t_y + df->capH - font->baseline;  // a common baseline
    if ( t_fb ) {

      drawGlyph( t_fb, x, y, font, g, true );
    }
    end = g->w ? x + g->x + g->w : x + g->adv;
    x += g->adv;
  }
  return end - t_x;
}

int gfxDigitsWidth( const char * t_text, int t_h ) { return digits( NULL, 0, 0, t_text, t_h ); }

int gfxDigits( const gfx_fb_t * t_fb, int t_x, int t_y, const char * t_text, int t_h ) {

  digits( t_fb, t_x, t_y + t_h - gfxDigitsHeight( t_h ), t_text, t_h );  // bottom aligned in t_h
  const gfx_font_t * df = digitFont( t_h );
  int                x  = t_x;
  for ( const char * p = t_text; *p; ) {

    uint32_t            cp = gfxNextCp( &p );
    const gfx_glyph_t * g  = findGlyph( df, cp );
    g                      = g ? g : glyphOf( fallbackFont( df->capH ), cp );
    x += g ? g->adv : 0;
  }
  return x;
}

// ---------------------------------------------------------------- icons

// The icon bitmap to draw t_px pixels square: its size index, and the scale of the 64-pixel one beyond it.
static int iconSizeIndex( int t_px ) {

  int best = 0;
  for ( int k = 0; k < kGfxIconSizes; ++k ) {

    if ( g_gfxIconSize[k] <= t_px ) {

      best = k;
    }
  }
  return best;
}

int gfxIconPxSize( int t_px ) {

  int top = g_gfxIconSize[kGfxIconSizes - 1];
  return t_px > top ? top * ( t_px / top ) : g_gfxIconSize[iconSizeIndex( t_px )];
}

// Draws (t_mode 0 off, 1 on, 2 invert) the icon, t_px pixels square.
static void icon( const gfx_fb_t * t_fb, int t_x, int t_y, uint8_t t_icon, int t_px, int t_mode ) {

  if ( t_icon >= GFX_ICON_COUNT ) {

    return;
  }
  int top   = g_gfxIconSize[kGfxIconSizes - 1];
  int k     = t_px > top ? kGfxIconSizes - 1 : iconSizeIndex( t_px );
  int size  = g_gfxIconSize[k];
  int scale = t_px > top ? t_px / top : 1;
  const uint8_t * bits = g_gfxIconBits[k] + (size_t)t_icon * (size_t)( size * size / 8 );
  for ( int row = 0; row < size * scale; ++row ) {

    for ( int col = 0; col < size * scale; ++col ) {

      int n = ( row / scale ) * size + col / scale;
      if ( bits[n >> 3] & ( 0x80u >> ( n & 7 ) ) ) {

        int x = t_x + col, y = t_y + row;
        gfxPixel( t_fb, x, y, t_mode == 2 ? !gfxGetPixel( t_fb, x, y ) : t_mode == 1 );
      }
    }
  }
}

void gfxIcon( const gfx_fb_t * t_fb, int t_x, int t_y, uint8_t t_icon, uint8_t t_scale, bool t_on ) {

  icon( t_fb, t_x, t_y, t_icon, kGfxIconSize * ( t_scale < 1 ? 1 : t_scale ), t_on ? 1 : 0 );
}

void gfxIconPx( const gfx_fb_t * t_fb, int t_x, int t_y, uint8_t t_icon, int t_px, bool t_on ) {

  icon( t_fb, t_x, t_y, t_icon, t_px, t_on ? 1 : 0 );
}

void gfxPanel( const gfx_fb_t * t_fb, const char * const t_lines[kGfxLines], uint8_t t_scale, float t_bar ) {

  uint8_t            scale = t_scale < 1 ? 1 : t_scale;
  const gfx_font_t * font  = gfxFont( scale );
  int                pitch = kGfxLineH * scale;
  int                room  = isnan( t_bar ) ? t_fb->height : t_fb->height - kGfxBarH - 1;
  gfxClear( t_fb );
  if ( scale >= 2 && room / kGfxLines > pitch ) {

    // A tall display: the four rows share its height, in the biggest font in which every line fits its width.
    pitch                            = room / kGfxLines;
    const gfx_font_t * const bigger[] = { &g_gfxFontXL, &g_gfxFontL };
    for ( size_t f = 0; f < sizeof bigger / sizeof bigger[0]; ++f ) {

      bool fits = bigger[f]->lineH <= pitch;
      for ( int k = 0; fits && k < kGfxLines; ++k ) {

        fits = !t_lines[k] || gfxFontTextWidth( t_lines[k], bigger[f] ) <= t_fb->width - 2;
      }
      if ( fits ) {

        font = bigger[f];
        break;
      }
    }
  }
  int left = font == &g_gfxFontSmall ? 0 : 1;
  for ( int k = 0; k < kGfxLines; ++k ) {

    if ( t_lines[k] ) {

      gfxFontTextOn( t_fb, left, k * pitch + ( pitch - font->lineH ) / 2, t_lines[k], font, true );
    }
  }
  if ( isnan( t_bar ) ) {

    return;
  }
  gfxBar( t_fb, 0, t_fb->height - kGfxBarH, t_fb->width, kGfxBarH, t_bar );
}

void gfxIconBold( const gfx_fb_t * t_fb, int t_x, int t_y, uint8_t t_icon, int t_px, int t_grow ) {

  int k = iconSizeIndex( t_px );
  if ( k >= 0 && t_icon < GFX_ICON_COUNT ) {

    int             size = g_gfxIconSize[k], ink = 0;
    const uint8_t * bits = g_gfxIconBits[k] + (size_t)t_icon * (size_t)( size * size / 8 );
    for ( int n = 0; n < size * size / 8; ++n ) {

      ink += __builtin_popcount( bits[n] );
    }
    t_grow = 3 * ink >= size * size ? 0 : t_grow;
  }
  for ( int dy = -t_grow; dy <= t_grow; ++dy ) {

    for ( int dx = -t_grow; dx <= t_grow; ++dx ) {

      icon( t_fb, t_x + dx, t_y + dy, t_icon, t_px, 1 );
    }
  }
}

void gfxIconXor( const gfx_fb_t * t_fb, int t_x, int t_y, uint8_t t_icon, int t_px ) {

  icon( t_fb, t_x, t_y, t_icon, t_px, 2 );
}
