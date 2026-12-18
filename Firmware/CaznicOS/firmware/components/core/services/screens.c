// screens.c – Layouts of the display screens, the device menu and notes (proposal §3.1–3.5). Every layout adapts to
// the display's size: numbers take the biggest digits that fit, text the biggest font, labels the 5×7 font (Inter
// 11 px on displays 96 pixels and taller).
#include "services/screens.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/value.h"

static const double kPi = 3.14159265358979323846;  // M_PI is not in strict C11

const char * const kScrMenuTitle = "Menu - motor off";

static const scr_info_t kInfo[SCR_TYPE_COUNT] = {
  [SCR_NONE]       = { "none", "Not used", 0, 0, { NULL }, NULL, 0 },
  [SCR_LINES]      = { "lines", "Four lines", 8, 4, { "Line 1", "Line 2", "Line 3", "Line 4" }, "Bar", 0 },
  [SCR_BIG]        = { "big", "Big number", 8, 1, { "Number" }, NULL, 1 },
  [SCR_NUMBER_BAR] = { "number_bar", "Number + bar", 8, 1, { "Number" }, "Bar", 1 },
  [SCR_BAR]        = { "bar", "Bar", 8, 0, { NULL }, "Bar", 1 },
  [SCR_TWO]        = { "two", "Two numbers", 8, 2, { "Number 1", "Number 2" }, NULL, 2 },
  [SCR_BIG_TWO]    = { "big_two", "Big + two small", 64, 3, { "Big number", "Small 1", "Small 2" }, NULL, 3 },
  [SCR_ROWS]       = { "rows", "Three rows", 64, 3, { "Row 1", "Row 2", "Row 3" }, NULL, 3 },
  [SCR_TILES]      = { "tiles", "Four tiles", 96, 4, { "Tile 1", "Tile 2", "Tile 3", "Tile 4" }, NULL, 4 },
  [SCR_GAUGE]      = { "gauge", "Gauge", 64, 1, { "Number" }, "Needle", 1 },
  [SCR_TREND]      = { "trend", "Trend", 64, 1, { "Number" }, NULL, 1 },
  [SCR_ICON]       = { "icon", "Icon + text", 8, 1, { "Text" }, NULL, 0 },
  [SCR_BATTERY]    = { "battery", "Battery", 8, 1, { "Charging" }, "Percent", 0 },
  [SCR_FILL]       = { "fill", "Number + fill", 8, 1, { "Number" }, "Bar", 0 },
};

const scr_info_t * scrInfo( uint8_t t_type ) { return t_type < SCR_TYPE_COUNT ? &kInfo[t_type] : NULL; }

int scrTypeById( const char * t_id ) {

  for ( int k = 0; t_id && k < SCR_TYPE_COUNT; ++k ) {

    if ( 0 == strcmp( kInfo[k].id, t_id ) ) {

      return k;
    }
  }
  return -1;
}

const char * scrIconId( uint8_t t_icon ) { return t_icon < kGfxIconOffered ? g_gfxIconId[t_icon] : NULL; }

const char * scrIconLabel( uint8_t t_icon ) { return t_icon < kGfxIconOffered ? g_gfxIconLabel[t_icon] : NULL; }

int scrIconById( const char * t_id ) {

  for ( int k = 0; t_id && k < kGfxIconOffered; ++k ) {

    if ( 0 == strcmp( g_gfxIconId[k], t_id ) ) {

      return (int)k;
    }
  }
  return -1;
}

bool scrHasIcon( uint8_t t_type ) { return SCR_ICON == t_type || SCR_FILL == t_type; }

bool scrFits( uint8_t t_type, uint16_t t_height ) { return t_type < SCR_TYPE_COUNT && t_height >= kInfo[t_type].minHeight; }

// ---------------------------------------------------------------- text helpers

typedef enum { ALIGN_LEFT, ALIGN_CENTER, ALIGN_RIGHT } align_t;

static int aligned( int t_x, int t_w, int t_width, align_t t_align ) {

  return t_align == ALIGN_LEFT ? t_x : t_align == ALIGN_RIGHT ? t_x + t_w - t_width : t_x + ( t_w - t_width ) / 2;
}

// The t_index-th label (separated by commas, trimmed) into t_out; "" when there is none.
static void labelOf( const scr_screen_t * t_s, int t_index, char * t_out, size_t t_size ) {

  t_out[0]         = '\0';
  const char * at  = t_s->labels;
  for ( int k = 0; k < t_index && at; ++k ) {

    at = strchr( at, ',' );
    at = at ? at + 1 : NULL;
  }
  if ( !at ) {

    return;
  }
  while ( *at == ' ' ) {

    ++at;
  }
  size_t n = strcspn( at, "," );
  while ( n > 0 && at[n - 1] == ' ' ) {

    --n;
  }
  n = n < t_size - 1 ? n : t_size - 1;
  memcpy( t_out, at, n );
  t_out[n] = '\0';
}

// Splits text that starts with a number into the number (with t_decimals ≥ 0 re-formatted) and the rest (its unit,
// trimmed). Text made only of '-' (no value: "--") counts as a number. False for any other text.
static bool splitNumber( const char * t_text, int8_t t_decimals, char * t_num, char * t_unit ) {

  t_num[0] = t_unit[0] = '\0';
  const char * p       = t_text;
  while ( *p == ' ' ) {

    ++p;
  }
  if ( *p && strspn( p, "-" ) == strlen( p ) ) {

    snprintf( t_num, kTextMax + 1, "%s", p );
    return true;
  }
  char * end = NULL;
  double v   = strtod( p, &end );
  if ( end == p || !isfinite( v ) || ( *p != '-' && *p != '+' && *p != '.' && !isdigit( (unsigned char)*p ) ) ) {

    return false;
  }
  if ( t_decimals >= 0 ) {

    snprintf( t_num, kTextMax + 1, "%.*f", t_decimals, v );
    if ( 0 == strcmp( t_num, "-0" ) || 0 == strncmp( t_num, "-0.", 3 ) ) {

      if ( strspn( t_num + 1, "0." ) == strlen( t_num + 1 ) ) {

        memmove( t_num, t_num + 1, strlen( t_num ) );  // never "-0"
      }
    }
  } else {

    size_t n = (size_t)( end - p );
    n        = n < kTextMax ? n : kTextMax;
    memcpy( t_num, p, n );
    t_num[n] = '\0';
  }
  while ( *end == ' ' ) {

    ++end;
  }
  snprintf( t_unit, kTextMax + 1, "%s", end );
  return true;
}

// True when a line of text size t_scale fits t_h pixels: the 5×7 font needs its 7 rows, the others their capitals,
// accents and descenders (all but the last two rows of the line box).
static bool lineFits( uint8_t t_scale, int t_h ) { return t_scale <= 1 ? t_h >= 7 : gfxFont( t_scale )->lineH - 2 <= t_h; }

// Text as big as fits (text size 1–t_max) in the box, its capitals centred; clipped at size 1 when even that is too
// wide.
static void textFit( const gfx_fb_t * t_fb, int t_x, int t_y, int t_w, int t_h, const char * t_text, align_t t_align,
                     uint8_t t_max, bool t_on ) {

  uint8_t scale = t_max;
  while ( scale > 1 && ( gfxTextWidth( t_text, scale ) > t_w || !lineFits( scale, t_h ) ) ) {

    --scale;
  }
  const gfx_font_t * f      = gfxFont( scale );
  int                width  = gfxTextWidth( t_text, scale );
  int                x      = width > t_w ? t_x : aligned( t_x, t_w, width, t_align );
  int                capTop = f->baseline - f->capH;
  gfxTextOn( t_fb, x, t_y + ( t_h - f->capH ) / 2 - capTop, t_text, scale, t_on );
}

// The text size of a unit beside digits t_h high.
static uint8_t unitScale( int t_h ) { return t_h >= 44 ? 3 : t_h >= 24 ? 2 : 1; }

// The height of the biggest digits of t_num that fit the box with t_unit beside them (its text size, gap and width
// with the gap in the pointers).
static int digitsFit( const char * t_num, const char * t_unit, int t_w, int t_h, uint8_t * t_us, int * t_gap,
                      int * t_uw ) {

  int digits = gfxDigitsHeight( t_h );
  for ( ;; ) {

    *t_us  = t_unit[0] ? unitScale( digits ) : 0;
    *t_gap = t_unit[0] ? ( digits >= 30 ? digits / 10 : 2 ) : 0;
    *t_uw  = t_unit[0] ? gfxTextWidth( t_unit, *t_us ) + *t_gap : 0;
    if ( digits <= 10 || gfxDigitsWidth( t_num, digits ) + *t_uw <= t_w ) {

      return digits;
    }
    digits = gfxDigitsHeight( digits - 1 );
  }
}

// The height of a value drawn as big as fits the box (drawValue): its digits, or the capitals of its text.
static int valueHeight( const char * t_text, int8_t t_decimals, int t_w, int t_h ) {

  char    num[kTextMax + 1], unit[kTextMax + 1];
  uint8_t us;
  int     gap, uw;
  if ( t_h >= 10 && splitNumber( t_text, t_decimals, num, unit ) ) {

    return digitsFit( num, unit, t_w, t_h, &us, &gap, &uw );
  }
  uint8_t scale = 4;
  while ( scale > 1 && ( gfxTextWidth( t_text, scale ) > t_w || !lineFits( scale, t_h ) ) ) {

    --scale;
  }
  return gfxFont( scale )->capH;
}

// A value as big as fits in the box: a number in big digits with its unit at their baseline, other text as big as
// fits.
static void drawValue( const gfx_fb_t * t_fb, int t_x, int t_y, int t_w, int t_h, const char * t_text, int8_t t_decimals,
                       align_t t_align ) {

  char num[kTextMax + 1], unit[kTextMax + 1];
  if ( !t_text[0] ) {

    return;
  }
  if ( t_h < 10 || !splitNumber( t_text, t_decimals, num, unit ) ) {

    textFit( t_fb, t_x, t_y, t_w, t_h, t_text, t_align, 4, true );
    return;
  }
  uint8_t us;
  int     gap, uw;
  int     digits = digitsFit( num, unit, t_w, t_h, &us, &gap, &uw );
  int     total = gfxDigitsWidth( num, digits ) + uw;
  int x     = total > t_w ? t_x : aligned( t_x, t_w, total, t_align );
  int y     = t_y + ( t_h - digits ) / 2;
  gfxDigits( t_fb, x, y, num, digits );
  if ( unit[0] ) {

    gfxText( t_fb, x + gfxDigitsWidth( num, digits ) + gap, y + digits - gfxFont( us )->baseline, unit, us );
  }
}

static void drawBar( const gfx_fb_t * t_fb, int t_x, int t_y, int t_w, int t_h, float t_pct ) {

  gfxBar( t_fb, t_x, t_y, t_w, t_h, t_pct );
}

static void dottedH( const gfx_fb_t * t_fb, int t_x, int t_y, int t_w ) {

  for ( int x = t_x; x < t_x + t_w; x += 2 ) {

    gfxPixel( t_fb, x, t_y, true );
  }
}

static void dottedV( const gfx_fb_t * t_fb, int t_x, int t_y, int t_h ) {

  for ( int y = t_y; y < t_y + t_h; y += 2 ) {

    gfxPixel( t_fb, t_x, y, true );
  }
}

// The font of labels: the 5×7 font, a 10 px pixel font on a display 96 pixels or taller.
static const gfx_font_t * labelFont( const gfx_fb_t * t_fb ) {

  return t_fb->height >= 96 ? &g_gfxFontLabel : &g_gfxFontSmall;
}

// The top of the capitals of a label at the top of the display: the 10 px font keeps three rows for the marks of
// its capitals (Ä, Á), the 5×7 font draws them in its seven rows.
static int labelTop( const gfx_fb_t * t_fb ) { return t_fb->height >= 96 ? 3 : 0; }

// Rows a label takes above a value.
static int labelRoom( const gfx_fb_t * t_fb ) { return t_fb->height >= 96 ? 14 : 10; }

// A label, cut to the box width, its capitals from t_y.
static void drawLabel( const gfx_fb_t * t_fb, int t_x, int t_y, int t_w, const char * t_text, align_t t_align ) {

  const gfx_font_t * f = labelFont( t_fb );
  char               cut[kTextMax + 1];
  size_t             n = gfxFontTextFit( t_text, f, t_w );
  snprintf( cut, sizeof cut, "%.*s", (int)( n < kTextMax ? n : kTextMax ), t_text );
  int y = t_y - ( f->baseline - f->capH );
  gfxFontTextOn( t_fb, aligned( t_x, t_w, gfxFontTextWidth( cut, f ), t_align ), y, cut, f, true );
}

static bool truthy( const char * t_text ) {

  if ( !t_text[0] ) {

    return false;
  }
  char * end = NULL;
  double v   = strtod( t_text, &end );
  if ( end != t_text ) {

    return v != 0;
  }
  char upper[8] = { 0 };
  for ( size_t k = 0; k < sizeof upper - 1 && t_text[k]; ++k ) {

    upper[k] = (char)toupper( (unsigned char)t_text[k] );
  }
  return 0 == strcmp( upper, "ON" ) || 0 == strcmp( upper, "TRUE" ) || 0 == strcmp( upper, "YES" );
}

// ---------------------------------------------------------------- screens

static void screenBig( const gfx_fb_t * t_fb, const scr_screen_t * t_s ) {

  char label[kTextMax + 1];
  labelOf( t_s, 0, label, sizeof label );
  int top = 0;
  if ( label[0] ) {

    drawLabel( t_fb, 0, labelTop( t_fb ), t_fb->width, label, ALIGN_LEFT );
    top = labelRoom( t_fb );
  }
  drawValue( t_fb, 0, top, t_fb->width, t_fb->height - top, t_s->slots[0], t_s->decimals, ALIGN_CENTER );
}

static void screenNumberBar( const gfx_fb_t * t_fb, const scr_screen_t * t_s ) {

  int  h     = t_fb->height;
  int  barH  = h >= 96 ? 14 : h >= 64 ? 12 : 7;
  char label[kTextMax + 1];
  labelOf( t_s, 0, label, sizeof label );
  int top = 0;
  if ( label[0] && h >= 64 ) {

    drawLabel( t_fb, 0, labelTop( t_fb ), t_fb->width, label, ALIGN_LEFT );
    top = labelRoom( t_fb );
  }
  drawValue( t_fb, 0, top, t_fb->width, h - barH - 2 - top, t_s->slots[0], t_s->decimals, ALIGN_CENTER );
  drawBar( t_fb, 0, h - barH, t_fb->width, barH, t_s->bar );
}

// The percent of a bar as text, "--" when it is not wired.
static void percentText( float t_pct, char * t_out, size_t t_size ) {

  if ( isnan( t_pct ) ) {

    snprintf( t_out, t_size, "--" );
  } else {

    snprintf( t_out, t_size, "%ld%%", lroundf( t_pct ) );
  }
}

static void screenBar( const gfx_fb_t * t_fb, const scr_screen_t * t_s ) {

  int  w = t_fb->width, h = t_fb->height;
  char label[kTextMax + 1], pct[12];
  labelOf( t_s, 0, label, sizeof label );
  percentText( t_s->bar, pct, sizeof pct );
  // Label and percent in one row, twice the size when both fit that way on a taller display.
  uint8_t scale = h >= 64 ? 2 : 1;
  while ( scale > 1 && gfxTextWidth( label, scale ) + gfxTextWidth( pct, scale ) + kGfxCharW * scale > w ) {

    --scale;
  }
  int rowH = 8 * scale + 2;
  int barH = h - rowH;
  barH     = barH > 24 ? 24 : barH;  // a tall display gets a bar, not a block
  int y0   = ( h - rowH - barH ) / 2;
  int pw   = gfxTextWidth( pct, scale );
  gfxText( t_fb, w - pw, y0, pct, scale );
  char   cut[kTextMax + 1];
  size_t max = gfxFontTextFit( label, gfxFont( scale ), w - pw - kGfxCharW * scale );
  snprintf( cut, sizeof cut, "%.*s", (int)( max < kTextMax ? max : kTextMax ), label );
  gfxText( t_fb, 0, y0, cut, scale );
  drawBar( t_fb, 0, y0 + rowH, w, barH, t_s->bar );
}

// Label above (when there is one) and the value below, in a cell.
static void cell( const gfx_fb_t * t_fb, const scr_screen_t * t_s, int t_slot, int t_label, int t_x, int t_y, int t_w,
                  int t_h ) {

  char label[kTextMax + 1];
  labelOf( t_s, t_label, label, sizeof label );
  int top = 0;
  if ( label[0] ) {

    drawLabel( t_fb, t_x + 1, t_y + 1 + labelTop( t_fb ), t_w - 2, label, ALIGN_CENTER );
    top = labelRoom( t_fb );
  }
  drawValue( t_fb, t_x + 2, t_y + top, t_w - 4, t_h - top, t_s->slots[t_slot], t_s->decimals, ALIGN_CENTER );
}

static void screenTwo( const gfx_fb_t * t_fb, const scr_screen_t * t_s ) {

  int half = t_fb->width / 2;
  cell( t_fb, t_s, 0, 0, 0, 0, half, t_fb->height );
  cell( t_fb, t_s, 1, 1, half, 0, t_fb->width - half, t_fb->height );
  dottedV( t_fb, half, 2, t_fb->height - 4 );
}

static void screenBigTwo( const gfx_fb_t * t_fb, const scr_screen_t * t_s ) {

  int  w = t_fb->width, h = t_fb->height;
  int  topH = h * 3 / 5;
  char label[kTextMax + 1];
  labelOf( t_s, 0, label, sizeof label );
  int y0 = 0;
  if ( label[0] ) {

    drawLabel( t_fb, 0, labelTop( t_fb ), w, label, ALIGN_LEFT );
    y0 = labelRoom( t_fb );
  }
  drawValue( t_fb, 0, y0, w, topH - y0 - 2, t_s->slots[0], t_s->decimals, ALIGN_CENTER );
  dottedH( t_fb, 0, topH, w );
  cell( t_fb, t_s, 1, 1, 0, topH + 2, w / 2, h - topH - 2 );
  cell( t_fb, t_s, 2, 2, w / 2, topH + 2, w - w / 2, h - topH - 2 );
  dottedV( t_fb, w / 2, topH + 4, h - topH - 4 );
}

static void screenRows( const gfx_fb_t * t_fb, const scr_screen_t * t_s ) {

  int w = t_fb->width, rowH = t_fb->height / 3;
  for ( int k = 0; k < 3; ++k ) {

    int  y = k * rowH;
    char label[kTextMax + 1];
    labelOf( t_s, k, label, sizeof label );
    int lx = 0;
    if ( label[0] ) {

      drawLabel( t_fb, 0, y + ( rowH - labelFont( t_fb )->capH ) / 2, w / 2, label, ALIGN_LEFT );
      lx = gfxFontTextWidth( label, labelFont( t_fb ) ) + 4;
      lx = lx < w / 2 ? lx : w / 2;
    }
    drawValue( t_fb, lx, y + 2, w - lx, rowH - 4, t_s->slots[k], t_s->decimals, ALIGN_RIGHT );
    if ( k > 0 ) {

      dottedH( t_fb, 0, y, w );
    }
  }
}

static void screenTiles( const gfx_fb_t * t_fb, const scr_screen_t * t_s ) {

  int w = t_fb->width / 2, h = t_fb->height / 2;
  for ( int k = 0; k < 4; ++k ) {

    cell( t_fb, t_s, k, k, ( k % 2 ) * w, ( k / 2 ) * h, w, h );
  }
  gfxFillRect( t_fb, w, 0, 1, t_fb->height, true );
  gfxFillRect( t_fb, 0, h, t_fb->width, 1, true );
}

static void screenGauge( const gfx_fb_t * t_fb, const scr_screen_t * t_s ) {

  int  w = t_fb->width, h = t_fb->height;
  char label[kTextMax + 1];
  labelOf( t_s, 0, label, sizeof label );
  int top = 0;
  if ( label[0] ) {

    drawLabel( t_fb, 0, labelTop( t_fb ), w, label, ALIGN_LEFT );
    top = labelRoom( t_fb );
  }
  int r  = w / 2 - 2 < h - top - 2 ? w / 2 - 2 : h - top - 2;
  int cx = w / 2, cy = top + ( h - top - r ) / 2 + r;  // the half circle in the middle of the room under the label
  // The arc, three pixels thick, from the left (0 %) over the top to the right (100 %).
  int steps = 4 * r;
  for ( int k = 0; k <= steps; ++k ) {

    double a = kPi * (double)k / steps;
    for ( int d = 0; d < 3; ++d ) {

      gfxPixel( t_fb, cx + (int)lround( ( r - d ) * cos( a ) ), cy - (int)lround( ( r - d ) * sin( a ) ), true );
    }
  }
  for ( int k = 0; k <= 4; ++k ) {

    double a = kPi * k / 4;
    gfxLine( t_fb, cx + (int)lround( ( r - 3 ) * cos( a ) ), cy - (int)lround( ( r - 3 ) * sin( a ) ),
             cx + (int)lround( ( r - 6 ) * cos( a ) ), cy - (int)lround( ( r - 6 ) * sin( a ) ), true );
  }
  // The number inside the arc, the pointer on the outer part of the radius, so it never crosses the number.
  int bw = r * 110 / 100, bh = r * 40 / 100;
  drawValue( t_fb, cx - bw / 2, cy - bh - 2, bw, bh, t_s->slots[0], t_s->decimals, ALIGN_CENTER );
  if ( !isnan( t_s->bar ) ) {

    float  pct = t_s->bar < 0 ? 0 : t_s->bar > 100 ? 100 : t_s->bar;
    double a   = kPi * ( 1.0 - pct / 100.0 );
    int    x0 = cx + (int)lround( r * 0.72 * cos( a ) ), y0 = cy - (int)lround( r * 0.72 * sin( a ) );
    int    x1 = cx + (int)lround( ( r - 4 ) * cos( a ) ), y1 = cy - (int)lround( ( r - 4 ) * sin( a ) );
    gfxLine( t_fb, x0, y0, x1, y1, true );
    gfxLine( t_fb, x0 + 1, y0, x1 + 1, y1, true );
    gfxLine( t_fb, x0, y0 + 1, x1, y1 + 1, true );
  }
}

static void screenTrend( const gfx_fb_t * t_fb, const scr_screen_t * t_s ) {

  int  w = t_fb->width, h = t_fb->height;
  int  topH = h >= 96 ? 20 : 12;
  char label[kTextMax + 1];
  labelOf( t_s, 0, label, sizeof label );
  drawLabel( t_fb, 0, ( topH - labelFont( t_fb )->capH ) / 2, w / 2, label, ALIGN_LEFT );
  drawValue( t_fb, w / 2, 0, w / 2, topH - 1, t_s->slots[0], t_s->decimals, ALIGN_RIGHT );
  int y0 = topH + 1, ph = h - y0;
  dottedH( t_fb, 0, h - 1, w );
  float lo = INFINITY, hi = -INFINITY;
  for ( uint8_t k = 0; k < t_s->trendCount; ++k ) {

    if ( isfinite( t_s->trend[k] ) ) {

      lo = t_s->trend[k] < lo ? t_s->trend[k] : lo;
      hi = t_s->trend[k] > hi ? t_s->trend[k] : hi;
    }
  }
  if ( t_s->trendCount < 2 || lo > hi ) {

    return;
  }
  if ( hi - lo < 1e-6f ) {

    lo -= 1;
    hi += 1;
  }
  if ( !isfinite( hi - lo ) || !( hi - lo > 0 ) ) {

    return;  // a range beyond the float range, or a flat line too large for ±1 to widen: the scaling would give NaN
  }
  int prevX = 0, prevY = 0;
  bool have = false;
  for ( uint8_t k = 0; k < t_s->trendCount; ++k ) {

    if ( !isfinite( t_s->trend[k] ) ) {

      have = false;
      continue;
    }
    int x = ( w - 1 ) - (int)( ( t_s->trendCount - 1 - k ) * ( w - 1 ) / ( kScrTrend - 1 ) );
    int y = y0 + ( ph - 2 ) - (int)lroundf( ( t_s->trend[k] - lo ) / ( hi - lo ) * (float)( ph - 2 ) );
    if ( have ) {

      gfxLine( t_fb, prevX, prevY, x, y, true );
    } else {

      gfxPixel( t_fb, x, y, true );
    }
    prevX = x;
    prevY = y;
    have  = true;
  }
}

static void screenIcon( const gfx_fb_t * t_fb, const scr_screen_t * t_s ) {

  int w = t_fb->width, h = t_fb->height;
  if ( h >= 96 ) {

    int size = gfxIconPxSize( h / 2 );
    gfxIconPx( t_fb, ( w - size ) / 2, h / 12, t_s->icon, size, true );
    int top = h / 12 + size + 4;
    textFit( t_fb, 2, top, w - 4, h - top - 2, t_s->slots[0], ALIGN_CENTER, 4, true );
    return;
  }
  // Side by side: the text as big as possible first, then the icon as big as the room left beside it.
  int     best = 16;
  uint8_t bestText = 0;
  for ( int k = kGfxIconSizes - 1; k >= 0; --k ) {

    int size = g_gfxIconSize[k];
    if ( size > h - 4 && size > 16 ) {

      continue;
    }
    int     room = w - size - 8;
    uint8_t ts   = h >= 48 ? 3 : 2;
    while ( ts > 1 && ( gfxTextWidth( t_s->slots[0], ts ) > room || !lineFits( ts, h ) ) ) {

      --ts;
    }
    if ( ts > bestText ) {

      best     = size;
      bestText = ts;
    }
  }
  gfxIconPx( t_fb, 2, ( h - best ) / 2, t_s->icon, best, true );
  textFit( t_fb, best + 8, 0, w - best - 8, h, t_s->slots[0], ALIGN_LEFT, h >= 48 ? 3 : 2, true );
}

// Bold lines for the icons of Number + fill, to stand beside the big digits: 1 pixel more on each side from 32
// pixels, 2 from 64 (the 24-pixel ones fill up).
static int fillGrow( int t_size ) { return t_size >= 64 ? 2 : t_size >= 32 ? 1 : 0; }

// Number + fill: the icon and the number as big as they fit, and instead of a bar the whole screen fills up from
// the left; everything under the fill is drawn inverted. Without a number it shows the bar's percent.
static void screenFill( const gfx_fb_t * t_fb, const scr_screen_t * t_s ) {

  int          w = t_fb->width, h = t_fb->height;
  char         pct[12];
  const char * value = t_s->slots[0];
  if ( !value[0] ) {

    percentText( t_s->bar, pct, sizeof pct );
    value = pct;
  }
  if ( h >= 96 ) {

    int size = gfxIconPxSize( h / 2 );
    int y    = h / 16 + 1;
    gfxIconBold( t_fb, ( w - size ) / 2, y, t_s->icon, size, fillGrow( size ) );
    int top = y + size + 4;
    drawValue( t_fb, 4, top, w - 8, h - top - 4, value, t_s->decimals, ALIGN_CENTER );
  } else {

    // Side by side: the icon size that leaves both biggest: the number, or three quarters of the icon (an icon
    // looks as big as digits three quarters its height), whichever is smaller.
    int best = 16, bestScore = -1;
    for ( int k = 0; k < kGfxIconSizes; ++k ) {

      int size = g_gfxIconSize[k];
      if ( size > h - 8 && size > 16 ) {

        continue;
      }
      int text  = valueHeight( value, t_s->decimals, w - size - 14, h - 4 );
      int score = size * 3 / 4 < text ? size * 3 / 4 : text;
      if ( score >= bestScore ) {

        best      = size;
        bestScore = score;
      }
    }
    int g = fillGrow( best );
    gfxIconBold( t_fb, 4 + g, ( h - best ) / 2, t_s->icon, best, g );
    int x = best + 2 * g + 10;
    drawValue( t_fb, x, 2, w - x - 2, h - 4, value, t_s->decimals, ALIGN_CENTER );
  }
  if ( !isnan( t_s->bar ) ) {

    float p = t_s->bar < 0 ? 0 : t_s->bar > 100 ? 100 : t_s->bar;
    gfxInvertRect( t_fb, 0, 0, (int)lroundf( p / 100.0f * (float)w ), h );
  }
}

static void screenBattery( const gfx_fb_t * t_fb, const scr_screen_t * t_s ) {

  // Beside the number on a wide display, above it on a square one.
  int  w = t_fb->width, h = t_fb->height;
  bool stacked = h >= 96;
  int  bw = stacked ? w * 60 / 100 : h >= 64 ? w / 2 : 56;
  int  bh = stacked ? h * 30 / 100 : h >= 64 ? h * 45 / 100 : h - 8;
  int  nw = bw / 16 < 3 ? 3 : bw / 16;
  int  bx = stacked ? ( w - bw - nw ) / 2 : 2, by = stacked ? h / 8 : ( h - bh ) / 2;
  // A rounded body with a 2-pixel outline, a rounded nub, and a rounded fill.
  int r = bh / 5 < 2 ? 2 : bh / 5;
  gfxFrameRound( t_fb, bx, by, bw, bh, r, true );
  gfxFrameRound( t_fb, bx + 1, by + 1, bw - 2, bh - 2, r - 1, true );
  int nh = bh - 2 * ( bh / 4 );
  gfxFillRound( t_fb, bx + bw + 1, by + bh / 4, nw, nh, nw / 2, true );
  gfxFillRect( t_fb, bx + bw, by + bh / 4 + 1, 2, nh - 2, true );
  if ( !isnan( t_s->bar ) ) {

    float pct  = t_s->bar < 0 ? 0 : t_s->bar > 100 ? 100 : t_s->bar;
    int   fill = (int)lroundf( pct / 100.0f * (float)( bw - 8 ) );
    if ( fill > 0 ) {

      gfxFillRound( t_fb, bx + 4, by + 4, fill, bh - 8, r - 3, true );
    }
  }
  if ( truthy( t_s->slots[0] ) ) {

    // The charging bolt, inverted wherever the fill is under it.
    int size = gfxIconPxSize( bh - 6 < 16 ? 16 : bh - 6 );
    gfxIconXor( t_fb, bx + ( bw - size ) / 2, by + ( bh - size ) / 2, GFX_ICON_BOLT, size );
  }
  char pct[12];
  percentText( t_s->bar, pct, sizeof pct );
  if ( stacked ) {

    int y = by + bh + 8;
    drawValue( t_fb, 4, y, w - 8, h - y - 4, pct, -1, ALIGN_CENTER );
    return;
  }
  int x = bx + bw + nw + 6;
  drawValue( t_fb, x, 0, w - x, h, pct, -1, ALIGN_CENTER );
}

static void renderScreen( const gfx_fb_t * t_fb, const scr_view_t * t_view ) {

  const scr_screen_t * s = &t_view->screen;
  switch ( s->type ) {

    case SCR_LINES: {
      const char * lines[kGfxLines] = { s->slots[0], s->slots[1], s->slots[2], s->slots[3] };
      gfxPanel( t_fb, lines, t_view->scale, s->bar );
      break;
    }
    case SCR_BIG: screenBig( t_fb, s ); break;
    case SCR_NUMBER_BAR: screenNumberBar( t_fb, s ); break;
    case SCR_BAR: screenBar( t_fb, s ); break;
    case SCR_TWO: screenTwo( t_fb, s ); break;
    case SCR_BIG_TWO: screenBigTwo( t_fb, s ); break;
    case SCR_ROWS: screenRows( t_fb, s ); break;
    case SCR_TILES: screenTiles( t_fb, s ); break;
    case SCR_GAUGE: screenGauge( t_fb, s ); break;
    case SCR_TREND: screenTrend( t_fb, s ); break;
    case SCR_ICON: screenIcon( t_fb, s ); break;
    case SCR_BATTERY: screenBattery( t_fb, s ); break;
    case SCR_FILL: screenFill( t_fb, s ); break;
    default: break;
  }
}

// ---------------------------------------------------------------- menu and notes

static void renderMenu( const gfx_fb_t * t_fb, const scr_menu_t * t_m ) {

  int w = t_fb->width, h = t_fb->height;
  int titleH = h <= 32 ? 8 : 10;
  int rowH   = h <= 32 ? 8 : h >= 96 ? 12 : 9;
  gfxFillRect( t_fb, 0, 0, w, titleH, true );
  gfxTextOn( t_fb, 2, ( titleH - 7 ) / 2, kScrMenuTitle, 1, false );
  int visible = ( h - titleH ) / rowH;
  int count   = t_m->count < kScrMenuRows ? t_m->count : kScrMenuRows;
  visible     = visible < count ? visible : count;
  int start   = t_m->cursor - visible / 2;
  start       = start > count - visible ? count - visible : start;
  start       = start < 0 ? 0 : start;
  for ( int k = start; k < start + visible; ++k ) {

    const scr_row_t * row      = &t_m->rows[k];
    int               y        = titleH + ( k - start ) * rowH;
    int               ty       = y + ( rowH - 7 ) / 2;
    bool              selected = k == t_m->cursor;
    char              value[kTextMax + 5];
    snprintf( value, sizeof value, selected && t_m->editing ? "<%s>" : "%s", row->value );
    int vw = gfxTextWidth( value, 1 );
    int vx = w - 2 - vw;
    if ( selected && !t_m->editing ) {

      gfxFillRect( t_fb, 0, y, w, rowH, true );
    }
    char   label[kTextMax + 1];
    int    room = vx - 4;  // negative when the value alone is wider than the display: then no label
    size_t max  = room > 0 ? gfxFontTextFit( row->label, gfxFont( 1 ), room ) : 0;
    snprintf( label, sizeof label, "%.*s", (int)( max < kTextMax ? max : kTextMax ), row->label );
    gfxTextOn( t_fb, 2, ty, label, 1, !( selected && !t_m->editing ) );
    if ( selected && t_m->editing ) {

      gfxFillRect( t_fb, vx - 2, y, vw + 4, rowH, true );
    }
    gfxTextOn( t_fb, vx, ty, value, 1, !selected );
  }
}

// A note, wrapped at spaces, centred, in the biggest text size (up to 3) in which it fits.
static void renderNote( const gfx_fb_t * t_fb, const char * t_note ) {

  for ( uint8_t scale = t_fb->height >= 96 ? 3 : 2; scale >= 1; --scale ) {

    const gfx_font_t * f       = gfxFont( scale );
    int                pitch   = f->lineH + ( scale > 1 ? 0 : 1 );
    int                maxRows = t_fb->height / pitch;
    char               lines[8][kScrNoteMax + 1];
    int                rows = 0;
    const char *       p    = t_note;
    bool               fits = true;
    while ( fits && *p ) {

      while ( *p == ' ' ) {

        ++p;
      }
      if ( !*p ) {

        break;
      }
      int n   = (int)strlen( p );
      int fit = (int)gfxFontTextFit( p, f, t_fb->width );
      if ( n > fit ) {

        int cut = fit;
        while ( cut > 0 && p[cut] != ' ' ) {

          --cut;
        }
        if ( cut == 0 && scale > 1 ) {

          fits = false;  // one word longer than a line: a smaller size
          break;
        }
        n = cut > 0 ? cut : fit > 0 ? fit : 1;  // at the smallest size a long word is cut
      }
      if ( rows >= maxRows || rows >= 8 ) {

        fits = false;
        break;
      }
      snprintf( lines[rows++], kScrNoteMax + 1, "%.*s", n, p );
      p += n;
    }
    if ( !fits && scale > 1 ) {

      continue;
    }
    int capTop = f->baseline - f->capH;
    int inkH   = ( rows - 1 ) * pitch + f->capH;  // from the first capital to the last baseline
    int top    = ( t_fb->height - inkH ) / 2 - capTop;
    for ( int k = 0; k < rows; ++k ) {

      gfxFontTextOn( t_fb, ( t_fb->width - gfxFontTextWidth( lines[k], f ) ) / 2, top + k * pitch, lines[k], f, true );
    }
    return;
  }
}

void scrRender( const gfx_fb_t * t_fb, const scr_view_t * t_view ) {

  gfxClear( t_fb );
  if ( !t_view->on ) {

    return;
  }
  switch ( t_view->mode ) {

    case SCR_VIEW_MENU: renderMenu( t_fb, &t_view->menu ); break;
    case SCR_VIEW_NOTE: renderNote( t_fb, t_view->note ); break;
    default: renderScreen( t_fb, t_view ); break;
  }
}

// ---------------------------------------------------------------- JSON

static const char * const kModes[] = { "screen", "menu", "note" };

static cJSON * utf8( const char * t_text ) {

  char out[4 * kScrNoteMax + 1];
  valueTextToUtf8( t_text, out, sizeof out );
  return cJSON_CreateString( out );
}

static void fromUtf8( const cJSON * t_item, char * t_out, size_t t_size ) {

  t_out[0] = '\0';
  if ( cJSON_IsString( t_item ) ) {

    valueTextFromUtf8( t_item->valuestring, t_out, t_size );
  }
}

// A float for JSON, rounded to 0.01 so it prints short; NaN as null.
static cJSON * number( float t_v ) {

  return isnan( t_v ) ? cJSON_CreateNull() : cJSON_CreateNumber( round( (double)t_v * 100.0 ) / 100.0 );
}

cJSON * scrViewToJson( const scr_view_t * t_view ) {

  cJSON * root = cJSON_CreateObject();
  cJSON_AddBoolToObject( root, "on", t_view->on );
  cJSON_AddNumberToObject( root, "scale", t_view->scale );
  cJSON_AddStringToObject( root, "mode", kModes[t_view->mode < 3 ? t_view->mode : 0] );
  if ( t_view->mode == SCR_VIEW_NOTE ) {

    cJSON_AddItemToObject( root, "note", utf8( t_view->note ) );
  } else if ( t_view->mode == SCR_VIEW_MENU ) {

    const scr_menu_t * m    = &t_view->menu;
    cJSON *            menu = cJSON_AddObjectToObject( root, "menu" );
    cJSON_AddNumberToObject( menu, "cursor", m->cursor );
    cJSON_AddBoolToObject( menu, "editing", m->editing );
    cJSON * rows = cJSON_AddArrayToObject( menu, "rows" );
    for ( uint8_t k = 0; k < m->count && k < kScrMenuRows; ++k ) {

      cJSON * row = cJSON_CreateArray();
      cJSON_AddItemToArray( row, utf8( m->rows[k].label ) );
      cJSON_AddItemToArray( row, utf8( m->rows[k].value ) );
      cJSON_AddItemToArray( rows, row );
    }
  } else {

    const scr_screen_t * s      = &t_view->screen;
    const scr_info_t *   info   = scrInfo( s->type );
    cJSON *              screen = cJSON_AddObjectToObject( root, "screen" );
    cJSON_AddStringToObject( screen, "type", info ? info->id : "none" );
    cJSON * slots = cJSON_AddArrayToObject( screen, "slots" );
    for ( uint8_t k = 0; info && k < info->slotCount; ++k ) {

      cJSON_AddItemToArray( slots, utf8( s->slots[k] ) );
    }
    cJSON_AddItemToObject( screen, "bar", number( s->bar ) );
    if ( s->labels[0] ) {

      cJSON_AddItemToObject( screen, "labels", utf8( s->labels ) );
    }
    if ( scrHasIcon( s->type ) && scrIconId( s->icon ) ) {

      cJSON_AddStringToObject( screen, "icon", scrIconId( s->icon ) );
    }
    if ( s->decimals >= 0 ) {

      cJSON_AddNumberToObject( screen, "decimals", s->decimals );
    }
    if ( s->type == SCR_TREND ) {

      cJSON * trend = cJSON_AddArrayToObject( screen, "trend" );
      for ( uint8_t k = 0; k < s->trendCount && k < kScrTrend; ++k ) {

        cJSON_AddItemToArray( trend, number( s->trend[k] ) );
      }
    }
  }
  return root;
}

bool scrViewFromJson( const cJSON * t_json, scr_view_t * t_view ) {

  memset( t_view, 0, sizeof *t_view );
  t_view->screen.bar      = NAN;
  t_view->screen.decimals = -1;
  if ( !cJSON_IsObject( t_json ) ) {

    return false;
  }
  t_view->on        = !cJSON_IsFalse( cJSON_GetObjectItemCaseSensitive( t_json, "on" ) );
  const cJSON * sc  = cJSON_GetObjectItemCaseSensitive( t_json, "scale" );
  t_view->scale     = (uint8_t)( cJSON_IsNumber( sc ) && sc->valuedouble >= 2 ? 2 : 1 );
  const cJSON * md  = cJSON_GetObjectItemCaseSensitive( t_json, "mode" );
  for ( uint8_t k = 0; k < 3; ++k ) {

    if ( cJSON_IsString( md ) && 0 == strcmp( md->valuestring, kModes[k] ) ) {

      t_view->mode = k;
    }
  }
  fromUtf8( cJSON_GetObjectItemCaseSensitive( t_json, "note" ), t_view->note, sizeof t_view->note );
  const cJSON * menu = cJSON_GetObjectItemCaseSensitive( t_json, "menu" );
  if ( cJSON_IsObject( menu ) ) {

    const cJSON * cursor = cJSON_GetObjectItemCaseSensitive( menu, "cursor" );
    t_view->menu.cursor  = (uint8_t)( cJSON_IsNumber( cursor ) && cursor->valuedouble > 0 ? cursor->valuedouble : 0 );
    t_view->menu.editing = cJSON_IsTrue( cJSON_GetObjectItemCaseSensitive( menu, "editing" ) );
    const cJSON * row;
    cJSON_ArrayForEach( row, cJSON_GetObjectItemCaseSensitive( menu, "rows" ) ) {

      if ( t_view->menu.count >= kScrMenuRows ) {

        break;
      }
      scr_row_t * out = &t_view->menu.rows[t_view->menu.count++];
      fromUtf8( cJSON_GetArrayItem( row, 0 ), out->label, sizeof out->label );
      fromUtf8( cJSON_GetArrayItem( row, 1 ), out->value, sizeof out->value );
    }
  }
  const cJSON * screen = cJSON_GetObjectItemCaseSensitive( t_json, "screen" );
  if ( cJSON_IsObject( screen ) ) {

    scr_screen_t * s    = &t_view->screen;
    const cJSON *  type = cJSON_GetObjectItemCaseSensitive( screen, "type" );
    int            t    = cJSON_IsString( type ) ? scrTypeById( type->valuestring ) : -1;
    s->type             = (uint8_t)( t < 0 ? SCR_NONE : t );
    uint8_t       k     = 0;
    const cJSON * slot;
    cJSON_ArrayForEach( slot, cJSON_GetObjectItemCaseSensitive( screen, "slots" ) ) {

      if ( k < kScrSlots ) {

        fromUtf8( slot, s->slots[k++], sizeof s->slots[0] );
      }
    }
    const cJSON * bar = cJSON_GetObjectItemCaseSensitive( screen, "bar" );
    s->bar            = cJSON_IsNumber( bar ) ? (float)bar->valuedouble : NAN;
    fromUtf8( cJSON_GetObjectItemCaseSensitive( screen, "labels" ), s->labels, sizeof s->labels );
    const cJSON * icon = cJSON_GetObjectItemCaseSensitive( screen, "icon" );
    int           i    = cJSON_IsString( icon ) ? scrIconById( icon->valuestring ) : -1;
    s->icon            = (uint8_t)( i < 0 ? 0 : i );
    const cJSON * dec  = cJSON_GetObjectItemCaseSensitive( screen, "decimals" );
    s->decimals        = (int8_t)( cJSON_IsNumber( dec ) && dec->valuedouble >= 0 && dec->valuedouble <= 6 ? dec->valuedouble : -1 );
    const cJSON * sample;
    cJSON_ArrayForEach( sample, cJSON_GetObjectItemCaseSensitive( screen, "trend" ) ) {

      if ( s->trendCount < kScrTrend ) {

        s->trend[s->trendCount++] = cJSON_IsNumber( sample ) ? (float)sample->valuedouble : NAN;
      }
    }
  }
  return true;
}
