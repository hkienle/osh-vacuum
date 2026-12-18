// test_gfx.c – Framebuffer drawing (pages layout, clipping, text in the bitmap fonts with accents, big digits,
// icons, rounded bars) and the standard display panel that display drivers render (PLAN §5.3.2): lines,
// bar, off, and the "unchanged" test that skips flushes.
#include <math.h>
#include <string.h>

#include "driver/drv_display.h"
#include "services/gfx.h"
#include "test_env.h"
#include "unity.h"

static uint8_t  s_buf[128 * 64 / 8];
static gfx_fb_t s_fb = { .buf = s_buf, .width = 128, .height = 64 };

void setUp( void ) { memset( s_buf, 0xA5, sizeof s_buf ); }

void tearDown( void ) {}

static int litPixels( int t_x, int t_y, int t_w, int t_h ) {

  int n = 0;
  for ( int y = t_y; y < t_y + t_h; ++y ) {

    for ( int x = t_x; x < t_x + t_w; ++x ) {

      n += gfxGetPixel( &s_fb, x, y );
    }
  }
  return n;
}

static void test_pixels_use_the_page_layout( void ) {

  gfxClear( &s_fb );
  TEST_ASSERT_EQUAL_size_t( 1024, gfxBytes( 128, 64 ) );
  gfxPixel( &s_fb, 0, 0, true );
  gfxPixel( &s_fb, 3, 9, true );
  gfxPixel( &s_fb, 127, 63, true );
  TEST_ASSERT_EQUAL_HEX8( 0x01, s_buf[0] );         // page 0, column 0, bit 0 = top row
  TEST_ASSERT_EQUAL_HEX8( 0x02, s_buf[128 + 3] );   // page 1, column 3, row 9 → bit 1
  TEST_ASSERT_EQUAL_HEX8( 0x80, s_buf[1023] );
  gfxPixel( &s_fb, 3, 9, false );
  TEST_ASSERT_EQUAL_HEX8( 0x00, s_buf[128 + 3] );
  gfxPixel( &s_fb, -1, 0, true );  // clipped, no write outside the buffer
  gfxPixel( &s_fb, 128, 0, true );
  gfxPixel( &s_fb, 0, 64, true );
  TEST_ASSERT_FALSE( gfxGetPixel( &s_fb, -1, 0 ) );
  TEST_ASSERT_EQUAL_INT( 2, litPixels( 0, 0, 128, 64 ) );
  gfxFillRect( &s_fb, 120, 60, 20, 20, true );
  TEST_ASSERT_EQUAL_INT( 2 - 1 + 8 * 4, litPixels( 0, 0, 128, 64 ) );  // 8×4 visible, one already lit
}

static void test_text_glyphs_and_scale( void ) {

  gfxClear( &s_fb );
  int x = gfxText( &s_fb, 0, 0, "A", 1 );
  TEST_ASSERT_EQUAL_INT( kGfxCharW, x );
  const uint8_t * a = gfxGlyph( 'A' );
  for ( int col = 0; col < 5; ++col ) {

    TEST_ASSERT_EQUAL_HEX8( a[col], s_buf[col] );  // the small font is the 5×7 font: 7 rows in page 0, row 7 blank
  }
  TEST_ASSERT_EQUAL_HEX8( 0x00, s_buf[5] );        // spacing column
  // Size 2 is a pixel font with 10-pixel capitals, not the 5×7 one doubled: a 16-pixel line, glyphs of their own
  // widths.
  gfxClear( &s_fb );
  x = gfxText( &s_fb, 0, 0, "A", 2 );
  TEST_ASSERT_EQUAL_INT( gfxFont( 2 )->lineH, 16 );
  TEST_ASSERT_TRUE( x > 5 && x < 12 );
  TEST_ASSERT_TRUE( litPixels( 0, 0, 12, 16 ) > 10 );
  TEST_ASSERT_EQUAL_INT( 0, litPixels( 0, 16, 128, 48 ) );
  TEST_ASSERT_TRUE( gfxTextWidth( "il", 2 ) < gfxTextWidth( "mw", 2 ) );  // proportional
  gfxClear( &s_fb );
  gfxText( &s_fb, 0, 0, "H", 2 );
  const gfx_font_t * m = gfxFont( 2 );
  TEST_ASSERT_EQUAL_INT( 0, litPixels( 0, 0, 16, m->baseline - m->capH ) );  // capitals exactly capH rows tall
  TEST_ASSERT_TRUE( litPixels( 0, m->baseline - m->capH, 16, 1 ) > 0 );
  TEST_ASSERT_TRUE( litPixels( 0, m->baseline - 1, 16, 1 ) > 0 );
  TEST_ASSERT_EQUAL_INT( 0, litPixels( 0, m->baseline, 16, 16 ) );
  for ( uint8_t scale = 1; scale <= 4; ++scale ) {

    TEST_ASSERT_EQUAL_INT( 8 * scale, gfxFont( scale )->lineH );
  }
  // degree sign, unknown characters, clipping at the right edge
  TEST_ASSERT_NOT_EQUAL( gfxGlyph( '?' ), gfxGlyph( 0x7F ) );
  TEST_ASSERT_EQUAL_PTR( gfxGlyph( '?' ), gfxGlyph( (char)0x80 ) );
  TEST_ASSERT_EQUAL_PTR( gfxGlyph( '?' ), gfxGlyph( '\n' ) );
  gfxClear( &s_fb );
  x = gfxText( &s_fb, 0, 0, "0123456789012345678901234567890", 1 );
  TEST_ASSERT_TRUE( x >= 128 && x < 128 + kGfxCharW );  // stops after the first glyph past the edge
}

// Draws t_text in size t_scale on a clear framebuffer and returns its pixels as a bit string (for comparing).
static void snapshot( const char * t_text, uint8_t t_scale, uint8_t t_out[128 * 64 / 8] ) {

  gfxClear( &s_fb );
  gfxText( &s_fb, 0, 0, t_text, t_scale );
  memcpy( t_out, s_buf, 128 * 64 / 8 );
}

static void test_text_accents_and_utf8( void ) {

  static uint8_t a[128 * 64 / 8], b[128 * 64 / 8], c[128 * 64 / 8];
  for ( uint8_t scale = 1; scale <= 3; ++scale ) {

    snapshot( "J\xC3\xA1nos", scale, a );  // János
    snapshot( "Janos", scale, b );
    snapshot( "J?nos", scale, c );
    TEST_ASSERT_TRUE( memcmp( a, b, sizeof a ) != 0 );
    TEST_ASSERT_TRUE( memcmp( a, c, sizeof a ) != 0 );
    TEST_ASSERT_EQUAL_INT( gfxTextWidth( "Janos", scale ), gfxTextWidth( "J\xC3\xA1nos", scale ) );
  }
  // Latin Extended-A, and the degree sign both as the internal byte and as UTF-8.
  snapshot( "\xC5\x81\xC3\xB3""d\xC5\xBA", 2, a );  // Łódź
  snapshot( "Lodz", 2, b );
  TEST_ASSERT_TRUE( memcmp( a, b, sizeof a ) != 0 );
  snapshot( "21\x7F", 2, a );
  snapshot( "21\xC2\xB0", 2, b );
  TEST_ASSERT_EQUAL_MEMORY( a, b, sizeof a );
  // A character without a glyph, a cut sequence and a stray continuation byte draw as '?'.
  snapshot( "?", 2, a );
  snapshot( "\xE2\x9C\x93", 2, b );  // ✓
  TEST_ASSERT_EQUAL_MEMORY( a, b, sizeof a );
  snapshot( "\xC3", 2, b );
  TEST_ASSERT_EQUAL_MEMORY( a, b, sizeof a );
  snapshot( "\xA1", 2, b );
  TEST_ASSERT_EQUAL_MEMORY( a, b, sizeof a );
  // Fitting counts whole characters.
  size_t n = gfxFontTextFit( "J\xC3\xA1nos", gfxFont( 1 ), 2 * kGfxCharW );
  TEST_ASSERT_EQUAL_UINT( 3, n );  // "J" and "á" (two bytes)
  TEST_ASSERT_EQUAL_UINT( 0, gfxFontTextFit( "W", gfxFont( 4 ), 3 ) );
}

static void test_big_digits_use_drawn_sizes( void ) {

  TEST_ASSERT_EQUAL_INT( 10, gfxDigitsHeight( 5 ) );  // the smallest
  int last = 0;
  for ( int h = 10; h <= 120; ++h ) {

    int d = gfxDigitsHeight( h );
    TEST_ASSERT_TRUE( d <= h && d >= last );
    last = d;
  }
  // Tabular: every digit takes the same room.
  TEST_ASSERT_EQUAL_INT( gfxDigits( &s_fb, 0, 0, "11", 40 ), gfxDigits( &s_fb, 0, 0, "88", 40 ) );
  TEST_ASSERT_EQUAL_INT( gfxDigits( &s_fb, 0, 0, "1234", 40 ), gfxDigits( &s_fb, 0, 0, "9999", 40 ) );
  gfxClear( &s_fb );
  int d = gfxDigitsHeight( 40 );
  gfxDigits( &s_fb, 0, 0, "8", 40 );
  TEST_ASSERT_EQUAL_INT( 0, litPixels( 0, 0, 128, 40 - d ) );        // bottom aligned
  TEST_ASSERT_TRUE( litPixels( 0, 40 - d, 128, 2 ) > 0 );           // top of the 8
  TEST_ASSERT_TRUE( litPixels( 0, 38, 128, 2 ) > 0 );               // its bottom on row 39
  TEST_ASSERT_EQUAL_INT( 0, litPixels( 0, 40, 128, 24 ) );
}

static void test_icons_drawn_at_their_size( void ) {

  TEST_ASSERT_EQUAL_INT( 16, gfxIconPxSize( 10 ) );
  TEST_ASSERT_EQUAL_INT( 24, gfxIconPxSize( 30 ) );
  TEST_ASSERT_EQUAL_INT( 64, gfxIconPxSize( 100 ) );
  TEST_ASSERT_EQUAL_INT( 128, gfxIconPxSize( 130 ) );
  for ( int k = 0; k < kGfxIconSizes; ++k ) {

    int size = g_gfxIconSize[k];
    for ( uint8_t icon = 0; icon < GFX_ICON_COUNT; ++icon ) {

      gfxClear( &s_fb );
      gfxIconPx( &s_fb, 0, 0, icon, size, true );
      int n = litPixels( 0, 0, size, size );
      TEST_ASSERT_TRUE_MESSAGE( n >= size / 2 && n < size * size / 2, "an icon is drawn, as lines (minus: one)" );
      TEST_ASSERT_EQUAL_INT( n, litPixels( 0, 0, 128, 64 ) );  // inside its square
    }
  }
  gfxClear( &s_fb );
  gfxIconPx( &s_fb, 0, 0, GFX_ICON_COUNT, 16, true );  // unknown: nothing
  TEST_ASSERT_EQUAL_INT( 0, litPixels( 0, 0, 128, 64 ) );
}

static void test_rounded_bar( void ) {

  gfxClear( &s_fb );
  gfxBar( &s_fb, 0, 0, 100, 12, 50 );
  TEST_ASSERT_FALSE( gfxGetPixel( &s_fb, 0, 0 ) );    // round corners
  TEST_ASSERT_FALSE( gfxGetPixel( &s_fb, 99, 11 ) );
  TEST_ASSERT_TRUE( gfxGetPixel( &s_fb, 50, 0 ) );    // the outline
  TEST_ASSERT_TRUE( gfxGetPixel( &s_fb, 0, 6 ) );
  TEST_ASSERT_TRUE( gfxGetPixel( &s_fb, 20, 6 ) );    // the fill
  TEST_ASSERT_FALSE( gfxGetPixel( &s_fb, 20, 1 ) );   // the gap
  TEST_ASSERT_FALSE( gfxGetPixel( &s_fb, 70, 6 ) );   // past the fill
  int half = litPixels( 2, 2, 96, 8 );
  gfxBar( &s_fb, 0, 0, 100, 12, 100 );
  TEST_ASSERT_TRUE( litPixels( 2, 2, 96, 8 ) > half * 3 / 2 );
  gfxBar( &s_fb, 0, 0, 100, 12, -5 );  // clamped: only the outline, its inside cleared
  TEST_ASSERT_EQUAL_INT( 0, litPixels( 2, 2, 96, 8 ) );
  gfxBar( &s_fb, 0, 0, 100, 12, NAN );
  TEST_ASSERT_EQUAL_INT( 0, litPixels( 2, 2, 96, 8 ) );
}

static void test_panel_lines_and_bar( void ) {

  const char * lines[kGfxLines] = { "A", NULL, "", "B" };
  gfxPanel( &s_fb, lines, 1, NAN );
  TEST_ASSERT_TRUE( litPixels( 0, 0, 6, 8 ) > 0 );
  TEST_ASSERT_EQUAL_INT( 0, litPixels( 0, 8, 128, 16 ) );
  TEST_ASSERT_TRUE( litPixels( 0, 24, 6, 8 ) > 0 );
  TEST_ASSERT_EQUAL_INT( 0, litPixels( 0, 32, 128, 32 ) );  // no bar
  // 50 % bar across the bottom kGfxBarH rows: more fill on the left half than on the right
  gfxPanel( &s_fb, lines, 1, 50 );
  int top = 64 - kGfxBarH;
  TEST_ASSERT_EQUAL_INT( 0, litPixels( 0, 32, 128, top - 32 ) );
  TEST_ASSERT_TRUE( litPixels( 0, top, 128, 1 ) > 120 );  // outline, round ends
  int left = litPixels( 2, top + 2, 62, 2 ), right = litPixels( 64, top + 2, 62, 2 );
  TEST_ASSERT_TRUE( left > 100 && right < 10 );
  gfxPanel( &s_fb, lines, 1, 250 );  // clamped to 100 %
  TEST_ASSERT_TRUE( litPixels( 64, top + 2, 62, 2 ) > 100 );
  gfxPanel( &s_fb, lines, 1, -5 );
  TEST_ASSERT_TRUE( litPixels( 2, top + 2, 124, 2 ) < 6 );
  // scale 2: line 2 starts at row 16
  const char * big[kGfxLines] = { NULL, "X", NULL, NULL };
  gfxPanel( &s_fb, big, 2, NAN );
  TEST_ASSERT_EQUAL_INT( 0, litPixels( 0, 0, 128, 16 ) );
  TEST_ASSERT_TRUE( litPixels( 0, 16, 12, 16 ) > 0 );
  // On a 128 × 128 display size 2 takes the bigger fonts: four rows of 32 pixels.
  static uint8_t tall[128 * 128 / 8];
  gfx_fb_t       fb = { .buf = tall, .width = 128, .height = 128 };
  const char *   hello[kGfxLines] = { "Hello", "J\xC3\xA1nos", NULL, NULL };
  gfxPanel( &fb, hello, 2, NAN );
  int rows[2] = { 0, 0 };
  for ( int y = 0; y < 64; ++y ) {

    for ( int x = 0; x < 128; ++x ) {

      rows[y / 32] += gfxGetPixel( &fb, x, y );
    }
  }
  TEST_ASSERT_TRUE( rows[0] > 150 && rows[1] > 150 );  // big glyphs in both rows
  int ink = 0;
  for ( int x = 0; x < 128; ++x ) {

    ink += gfxGetPixel( &fb, x, 20 );
  }
  TEST_ASSERT_TRUE( ink > 8 );  // row 1 still has ink at y 20: taller than a 16-pixel line
}

static void test_driver_display_renders_a_view_and_names_its_inputs( void ) {

  drv_model_t m = { .isDisplay = true, .display = { .width = 128, .height = 64 } };
  TEST_ASSERT_EQUAL_size_t( 1024, drvDisplayBytes( &m ) );
  scr_view_t v;
  memset( &v, 0, sizeof v );
  v.on          = true;
  v.scale       = 1;
  v.screen.type = SCR_LINES;
  v.screen.bar  = NAN;
  strcpy( v.screen.slots[0], "21.5\x7F" "C" );
  drvDisplayRender( &m, s_buf, &v );
  TEST_ASSERT_TRUE( litPixels( 0, 0, 128, 8 ) > 0 );
  v.on = false;
  drvDisplayRender( &m, s_buf, &v );
  TEST_ASSERT_EQUAL_INT( 0, litPixels( 0, 0, 128, 64 ) );
  drv_model_t sensor = { .isDisplay = false };
  TEST_ASSERT_EQUAL_size_t( 0, drvDisplayBytes( &sensor ) );
  // Screen 1 keeps the inputs displays had before screens: line1…line4 and bar.
  char id[8];
  drvDisplayPortId( 0, 0, id, sizeof id );
  TEST_ASSERT_EQUAL_STRING( "line1", id );
  drvDisplayPortId( 0, 4, id, sizeof id );
  TEST_ASSERT_EQUAL_STRING( "bar", id );
  drvDisplayPortId( 2, 3, id, sizeof id );
  TEST_ASSERT_EQUAL_STRING( "s3_4", id );
  drvDisplayPortId( 3, 4, id, sizeof id );
  TEST_ASSERT_EQUAL_STRING( "s4_bar", id );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_pixels_use_the_page_layout );
  RUN_TEST( test_text_glyphs_and_scale );
  RUN_TEST( test_text_accents_and_utf8 );
  RUN_TEST( test_big_digits_use_drawn_sizes );
  RUN_TEST( test_icons_drawn_at_their_size );
  RUN_TEST( test_rounded_bar );
  RUN_TEST( test_panel_lines_and_bar );
  RUN_TEST( test_driver_display_renders_a_view_and_names_its_inputs );
  return UNITY_END();
}
