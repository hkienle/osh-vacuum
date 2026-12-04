// test_gfx.c – Framebuffer drawing (pages layout, clipping, 5×7 text at two scales) and the standard display panel
// that display drivers render (PLAN §5.3.2): lines, bar, off, and the "unchanged" test that skips flushes.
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

    TEST_ASSERT_EQUAL_HEX8( a[col], s_buf[col] );  // 7 rows fit in page 0, row 7 stays blank
  }
  TEST_ASSERT_EQUAL_HEX8( 0x00, s_buf[5] );        // spacing column
  // scale 2 doubles every pixel
  gfxClear( &s_fb );
  x = gfxText( &s_fb, 0, 0, "A", 2 );
  TEST_ASSERT_EQUAL_INT( 2 * kGfxCharW, x );
  int ones = 0;
  for ( int col = 0; col < 5; ++col ) {

    for ( int bit = 0; bit < 7; ++bit ) ones += ( a[col] >> bit ) & 1;
  }
  TEST_ASSERT_EQUAL_INT( 4 * ones, litPixels( 0, 0, 12, 16 ) );
  // degree sign, unknown characters, clipping at the right edge
  TEST_ASSERT_NOT_EQUAL( gfxGlyph( '?' ), gfxGlyph( 0x7F ) );
  TEST_ASSERT_EQUAL_PTR( gfxGlyph( '?' ), gfxGlyph( (char)0x80 ) );
  TEST_ASSERT_EQUAL_PTR( gfxGlyph( '?' ), gfxGlyph( '\n' ) );
  gfxClear( &s_fb );
  x = gfxText( &s_fb, 0, 0, "0123456789012345678901234567890", 1 );
  TEST_ASSERT_TRUE( x >= 128 && x < 128 + kGfxCharW );  // stops after the first glyph past the edge
}

static void test_panel_lines_and_bar( void ) {

  const char * lines[kGfxLines] = { "A", NULL, "", "B" };
  gfxPanel( &s_fb, lines, 1, NAN );
  TEST_ASSERT_TRUE( litPixels( 0, 0, 6, 8 ) > 0 );
  TEST_ASSERT_EQUAL_INT( 0, litPixels( 0, 8, 128, 16 ) );
  TEST_ASSERT_TRUE( litPixels( 0, 24, 6, 8 ) > 0 );
  TEST_ASSERT_EQUAL_INT( 0, litPixels( 0, 32, 128, 32 ) );  // no bar
  // 50 % bar: framed, inner fill (128 - 4) / 2 = 62 columns of 2 rows
  gfxPanel( &s_fb, lines, 1, 50 );
  int top = 64 - kGfxBarH;
  TEST_ASSERT_EQUAL_INT( 128, litPixels( 0, top, 128, 1 ) );
  TEST_ASSERT_EQUAL_INT( 128, litPixels( 0, top + kGfxBarH - 1, 128, 1 ) );
  TEST_ASSERT_EQUAL_INT( 62 * 2 + 2 * 2, litPixels( 0, top + 2, 128, 2 ) );  // fill + side frame
  TEST_ASSERT_EQUAL_INT( 2, litPixels( 0, top + 1, 128, 1 ) );              // only the side frame
  gfxPanel( &s_fb, lines, 1, 250 );  // clamped to 100 %
  TEST_ASSERT_EQUAL_INT( 124 * 2 + 4, litPixels( 0, top + 2, 128, 2 ) );
  gfxPanel( &s_fb, lines, 1, -5 );
  TEST_ASSERT_EQUAL_INT( 4, litPixels( 0, top + 2, 128, 2 ) );
  // scale 2: line 2 starts at row 16
  const char * big[kGfxLines] = { NULL, "X", NULL, NULL };
  gfxPanel( &s_fb, big, 2, NAN );
  TEST_ASSERT_EQUAL_INT( 0, litPixels( 0, 0, 128, 16 ) );
  TEST_ASSERT_TRUE( litPixels( 0, 16, 12, 16 ) > 0 );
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
  RUN_TEST( test_panel_lines_and_bar );
  RUN_TEST( test_driver_display_renders_a_view_and_names_its_inputs );
  return UNITY_END();
}
