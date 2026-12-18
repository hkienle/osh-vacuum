// test_screens.c – The display screens (proposal §3): every layout on every display size draws inside the display,
// numbers take big digits and their unit, Four lines is today's panel, the menu marks the cursor and the edited
// value, notes wrap, and a view survives the round trip through the mirror's JSON.
// With SCREENS_DUMP=<folder> every rendering is also written there as a PBM picture, to look at.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "services/screens.h"
#include "test_env.h"
#include "unity.h"

static uint8_t s_buf[128 * 128 / 8];

void setUp( void ) {}

void tearDown( void ) {}

static gfx_fb_t fbOf( uint16_t t_w, uint16_t t_h ) {

  memset( s_buf, 0xA5, sizeof s_buf );
  return (gfx_fb_t){ .buf = s_buf, .width = t_w, .height = t_h };
}

static int lit( const gfx_fb_t * t_fb, int t_x, int t_y, int t_w, int t_h ) {

  int n = 0;
  for ( int y = t_y; y < t_y + t_h; ++y ) {

    for ( int x = t_x; x < t_x + t_w; ++x ) {

      n += gfxGetPixel( t_fb, x, y );
    }
  }
  return n;
}

// The lowest and highest lit row (-1 when nothing is lit).
static void litRows( const gfx_fb_t * t_fb, int * t_top, int * t_bottom ) {

  *t_top = *t_bottom = -1;
  for ( int y = 0; y < t_fb->height; ++y ) {

    if ( lit( t_fb, 0, y, t_fb->width, 1 ) ) {

      *t_top    = *t_top < 0 ? y : *t_top;
      *t_bottom = y;
    }
  }
}

static void dump( const gfx_fb_t * t_fb, const char * t_name ) {

  const char * folder = getenv( "SCREENS_DUMP" );
  if ( !folder ) {

    return;
  }
  char path[512];
  snprintf( path, sizeof path, "%s/%s_%ux%u.pbm", folder, t_name, t_fb->width, t_fb->height );
  FILE * f = fopen( path, "w" );
  if ( !f ) {

    return;
  }
  fprintf( f, "P1\n%u %u\n", t_fb->width, t_fb->height );
  for ( int y = 0; y < t_fb->height; ++y ) {

    for ( int x = 0; x < t_fb->width; ++x ) {

      fputc( gfxGetPixel( t_fb, x, y ) ? '1' : '0', f );
    }
    fputc( '\n', f );
  }
  fclose( f );
}

// A view of every screen type with typical values.
static scr_view_t sample( uint8_t t_type ) {

  scr_view_t v;
  memset( &v, 0, sizeof v );
  v.on              = true;
  v.scale           = 1;
  v.screen.type     = t_type;
  v.screen.bar      = NAN;
  v.screen.decimals = -1;
  scr_screen_t * s  = &v.screen;
  switch ( t_type ) {

    case SCR_LINES:
      strcpy( s->slots[0], "Speed 60 %" );
      strcpy( s->slots[1], "Battery 11.8 V" );
      strcpy( s->slots[2], "Temp 31 \x7F" "C" );
      strcpy( s->slots[3], "Ready" );
      s->bar = 60;
      break;
    case SCR_BIG: strcpy( s->slots[0], "23.5 \x7F" "C" ); strcpy( s->labels, "Temperature" ); break;
    case SCR_NUMBER_BAR: strcpy( s->slots[0], "60 %" ); strcpy( s->labels, "Speed" ); s->bar = 60; break;
    case SCR_BAR: strcpy( s->labels, "Battery" ); s->bar = 76; break;
    case SCR_TWO:
      strcpy( s->slots[0], "60 %" );
      strcpy( s->slots[1], "11.8 V" );
      strcpy( s->labels, "Speed, Battery" );
      break;
    case SCR_BIG_TWO:
      strcpy( s->slots[0], "1250 rpm" );
      strcpy( s->slots[1], "4.2 A" );
      strcpy( s->slots[2], "31 \x7F" "C" );
      strcpy( s->labels, "Motor, Current, Temp" );
      break;
    case SCR_ROWS:
      strcpy( s->slots[0], "60 %" );
      strcpy( s->slots[1], "11.8 V" );
      strcpy( s->slots[2], "31 \x7F" "C" );
      strcpy( s->labels, "Speed, Battery, Temp" );
      break;
    case SCR_TILES:
      strcpy( s->slots[0], "60 %" );
      strcpy( s->slots[1], "11.8 V" );
      strcpy( s->slots[2], "31 \x7F" "C" );
      strcpy( s->slots[3], "4.2 A" );
      strcpy( s->labels, "Speed, Battery, Temp, Current" );
      break;
    case SCR_GAUGE: strcpy( s->slots[0], "4.2 A" ); strcpy( s->labels, "Current" ); s->bar = 35; break;
    case SCR_TREND:
      strcpy( s->slots[0], "31.4 \x7F" "C" );
      strcpy( s->labels, "Temperature" );
      for ( int k = 0; k < kScrTrend; ++k ) {

        s->trend[s->trendCount++] = roundf( ( 30.0f + 3.0f * sinf( (float)k / 6.0f ) ) * 100.0f ) / 100.0f;  // as the node keeps them
      }
      break;
    case SCR_ICON: strcpy( s->slots[0], "Too hot" ); s->icon = (uint8_t)scrIconById( "warning" ); break;
    case SCR_BATTERY: strcpy( s->slots[0], "ON" ); s->bar = 64; break;
    case SCR_FILL: strcpy( s->slots[0], "850 W" ); s->bar = 40; s->icon = (uint8_t)scrIconById( "power" ); break;
    default: break;
  }
  return v;
}

static void test_every_screen_draws_inside_every_display_it_fits( void ) {

  static const uint16_t kHeights[] = { 32, 64, 128 };
  for ( size_t h = 0; h < sizeof kHeights / sizeof kHeights[0]; ++h ) {

    for ( uint8_t t = SCR_LINES; t < SCR_TYPE_COUNT; ++t ) {

      if ( !scrFits( t, kHeights[h] ) ) {

        continue;
      }
      gfx_fb_t   fb = fbOf( 128, kHeights[h] );
      scr_view_t v  = sample( t );
      scrRender( &fb, &v );
      dump( &fb, scrInfo( t )->id );
      char what[64];
      snprintf( what, sizeof what, "%s on 128x%u", scrInfo( t )->id, kHeights[h] );
      int n = lit( &fb, 0, 0, 128, kHeights[h] );
      TEST_ASSERT_TRUE_MESSAGE( n > 40, what );
      TEST_ASSERT_TRUE_MESSAGE( n < 128 * kHeights[h] * 3 / 4, what );
    }
  }
  TEST_ASSERT_FALSE( scrFits( SCR_TILES, 64 ) );
  TEST_ASSERT_FALSE( scrFits( SCR_GAUGE, 32 ) );
  TEST_ASSERT_TRUE( scrFits( SCR_BIG, 32 ) );
}

static void test_a_big_number_fills_the_height_with_its_unit_beside_it( void ) {

  gfx_fb_t   fb = fbOf( 128, 64 );
  scr_view_t v  = sample( SCR_BIG );
  v.screen.labels[0] = '\0';
  strcpy( v.screen.slots[0], "64 %" );
  scrRender( &fb, &v );
  int top, bottom;
  litRows( &fb, &top, &bottom );
  TEST_ASSERT_TRUE( bottom - top >= 50 );  // digits almost as tall as the display
  // The unit sits at the bottom right in the 5×7 font: the top right is empty.
  int right = 0;
  for ( int x = 127; x >= 0 && !right; --x ) {

    right = lit( &fb, x, 0, 1, 64 ) ? x : 0;
  }
  TEST_ASSERT_EQUAL_INT( 0, lit( &fb, right - 4, top, 5, 20 ) );
  TEST_ASSERT_TRUE( lit( &fb, right - 10, bottom - 7, 11, 8 ) > 0 );

  // A fixed number of decimals re-formats the number; text that is no number stays text.
  strcpy( v.screen.slots[0], "23.5 \x7F" "C" );
  v.screen.decimals = 0;
  scrRender( &fb, &v );
  gfx_fb_t   fb2 = { .buf = (uint8_t[1024]){ 0 }, .width = 128, .height = 64 };
  scr_view_t w   = v;
  strcpy( w.screen.slots[0], "24 \x7F" "C" );
  w.screen.decimals = -1;
  scrRender( &fb2, &w );
  TEST_ASSERT_EQUAL_MEMORY( fb.buf, fb2.buf, 1024 );
  strcpy( v.screen.slots[0], "Ready" );
  scrRender( &fb, &v );
  TEST_ASSERT_TRUE( lit( &fb, 0, 0, 128, 64 ) > 20 );
  strcpy( v.screen.slots[0], "--" );
  scrRender( &fb, &v );
  TEST_ASSERT_TRUE( lit( &fb, 0, 0, 128, 64 ) > 20 );
}

static void test_four_lines_is_todays_panel( void ) {

  gfx_fb_t   fb = fbOf( 128, 64 );
  scr_view_t v  = sample( SCR_LINES );
  scrRender( &fb, &v );
  uint8_t    want[1024];
  gfx_fb_t   panel = { .buf = want, .width = 128, .height = 64 };
  const char * lines[kGfxLines] = { v.screen.slots[0], v.screen.slots[1], v.screen.slots[2], v.screen.slots[3] };
  gfxPanel( &panel, lines, 1, 60 );
  TEST_ASSERT_EQUAL_MEMORY( want, s_buf, 1024 );
  v.on = false;
  scrRender( &fb, &v );
  TEST_ASSERT_EQUAL_INT( 0, lit( &fb, 0, 0, 128, 64 ) );
}

static void test_the_menu_marks_the_cursor_and_the_edited_value( void ) {

  scr_view_t v;
  memset( &v, 0, sizeof v );
  v.on   = true;
  v.mode = SCR_VIEW_MENU;
  const char * labels[] = { "Maximum speed", "Start ramp", "LED brightness", "Info", "Battery", "Close" };
  for ( int k = 0; k < 6; ++k ) {

    strcpy( v.menu.rows[k].label, labels[k] );
    strcpy( v.menu.rows[k].value, k < 3 ? "80 %" : "" );
  }
  v.menu.count  = 6;
  v.menu.cursor = 1;
  gfx_fb_t fb   = fbOf( 128, 64 );
  scrRender( &fb, &v );
  dump( &fb, "menu" );
  // Title bar inverted, the cursor row (row 1 → y 19–27) inverted across the width.
  TEST_ASSERT_TRUE( lit( &fb, 0, 0, 128, 10 ) > 128 * 10 / 2 );
  TEST_ASSERT_TRUE( lit( &fb, 0, 19, 128, 9 ) > 128 * 9 / 2 );
  TEST_ASSERT_TRUE( lit( &fb, 0, 10, 128, 9 ) < 128 * 9 / 3 );
  // Editing inverts only the value.
  v.menu.editing = true;
  scrRender( &fb, &v );
  dump( &fb, "menu_editing" );
  TEST_ASSERT_TRUE( lit( &fb, 0, 19, 40, 9 ) < 40 * 9 / 3 );
  TEST_ASSERT_TRUE( lit( &fb, 90, 19, 38, 9 ) > 38 * 9 / 2 );
  // On 128×32 three rows fit under the title; the cursor stays visible further down the list.
  v.menu.editing = false;
  v.menu.cursor  = 5;
  fb             = fbOf( 128, 32 );
  scrRender( &fb, &v );
  dump( &fb, "menu" );
  TEST_ASSERT_TRUE( lit( &fb, 0, 24, 128, 8 ) > 128 * 8 / 2 );
}

static void test_notes_wrap_and_centre( void ) {

  scr_view_t v;
  memset( &v, 0, sizeof v );
  v.on   = true;
  v.mode = SCR_VIEW_NOTE;
  strcpy( v.note, "Stop the motor to open the menu" );
  gfx_fb_t fb = fbOf( 128, 32 );
  scrRender( &fb, &v );
  dump( &fb, "note" );
  int top, bottom;
  litRows( &fb, &top, &bottom );
  TEST_ASSERT_TRUE( top > 0 && bottom < 31 );
  TEST_ASSERT_TRUE( bottom - top > 10 );  // more than one line
}

static void test_number_and_fill_inverts_what_the_fill_covers( void ) {

  gfx_fb_t   fb = fbOf( 128, 64 );
  scr_view_t v  = sample( SCR_FILL );
  v.screen.bar  = 50;
  scrRender( &fb, &v );
  int left = lit( &fb, 0, 0, 64, 64 ), right = lit( &fb, 64, 0, 64, 64 );
  TEST_ASSERT_TRUE( left > 64 * 64 / 2 && left < 64 * 64 - 100 );  // filled, the icon dark in it
  TEST_ASSERT_TRUE( right > 40 && right < 64 * 64 / 4 );            // the digits lit on dark
  TEST_ASSERT_TRUE( gfxGetPixel( &fb, 0, 0 ) && gfxGetPixel( &fb, 63, 63 ) );
  TEST_ASSERT_FALSE( gfxGetPixel( &fb, 64, 0 ) || gfxGetPixel( &fb, 127, 63 ) );
  // Not wired: no fill. Full: all of it, the picture inverted.
  v.screen.bar = NAN;
  scrRender( &fb, &v );
  int plain = lit( &fb, 0, 0, 128, 64 );
  TEST_ASSERT_TRUE( plain > 100 && plain < 128 * 64 / 4 );
  v.screen.bar = 250;
  scrRender( &fb, &v );
  TEST_ASSERT_EQUAL_INT( 128 * 64 - plain, lit( &fb, 0, 0, 128, 64 ) );
  // Without a number it shows the bar's percent.
  v.screen.slots[0][0] = '\0';
  v.screen.bar         = 0;
  scrRender( &fb, &v );
  int zero = lit( &fb, 0, 0, 128, 64 );
  v.screen.bar = NAN;
  scrRender( &fb, &v );
  TEST_ASSERT_TRUE( zero > lit( &fb, 0, 0, 128, 64 ) );  // "0%" against "--"
  TEST_ASSERT_TRUE( scrHasIcon( SCR_FILL ) && scrHasIcon( SCR_ICON ) && !scrHasIcon( SCR_BIG ) );
}

static void test_a_view_survives_the_mirror_json( void ) {

  for ( uint8_t t = SCR_LINES; t < SCR_TYPE_COUNT; ++t ) {

    scr_view_t v = sample( t );
    cJSON *    j = scrViewToJson( &v );
    scr_view_t back;
    TEST_ASSERT_TRUE( scrViewFromJson( j, &back ) );
    cJSON_Delete( j );
    gfx_fb_t a = fbOf( 128, 128 );
    scrRender( &a, &v );
    uint8_t  copy[sizeof s_buf];
    memcpy( copy, s_buf, sizeof copy );
    scrRender( &a, &back );
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE( copy, s_buf, sizeof copy, scrInfo( t )->id );
  }
  scr_view_t v = sample( SCR_BIG );
  cJSON *    j = scrViewToJson( &v );
  char *     text = cJSON_PrintUnformatted( j );
  TEST_ASSERT_NOT_NULL( strstr( text, "\"23.5 \xC2\xB0" "C\"" ) );  // UTF-8 on the wire
  TEST_ASSERT_NOT_NULL( strstr( text, "\"bar\":null" ) );
  cJSON_free( text );
  cJSON_Delete( j );
  scr_view_t none;
  TEST_ASSERT_FALSE( scrViewFromJson( NULL, &none ) );
}

static void test_types_and_icons_by_id( void ) {

  TEST_ASSERT_EQUAL_INT( SCR_GAUGE, scrTypeById( "gauge" ) );
  TEST_ASSERT_EQUAL_INT( -1, scrTypeById( "pie" ) );
  TEST_ASSERT_EQUAL_STRING( "Big + two small", scrInfo( SCR_BIG_TWO )->name );
  TEST_ASSERT_NULL( scrInfo( SCR_TYPE_COUNT ) );
  TEST_ASSERT_EQUAL_STRING( "lock", scrIconId( (uint8_t)scrIconById( "lock" ) ) );
  TEST_ASSERT_NULL( scrIconId( GFX_ICON_BOLT ) );
  TEST_ASSERT_EQUAL_INT( 4, gfxTextWidth( "", 1 ) + 4 );
  TEST_ASSERT_EQUAL_INT( 11, gfxTextWidth( "ab", 1 ) );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_every_screen_draws_inside_every_display_it_fits );
  RUN_TEST( test_a_big_number_fills_the_height_with_its_unit_beside_it );
  RUN_TEST( test_four_lines_is_todays_panel );
  RUN_TEST( test_the_menu_marks_the_cursor_and_the_edited_value );
  RUN_TEST( test_notes_wrap_and_centre );
  RUN_TEST( test_number_and_fill_inverts_what_the_fill_covers );
  RUN_TEST( test_a_view_survives_the_mirror_json );
  RUN_TEST( test_types_and_icons_by_id );
  return UNITY_END();
}
