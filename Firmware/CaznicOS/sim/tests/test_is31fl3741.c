// test_is31fl3741.c – The native RGB matrix node (Adafruit 5201, IS31FL3741) against the fake chip of
// port_host/fake_is31fl3741.c (the datasheet's register file: unlock, five pages, reset and ID registers). Checked:
// the start sequence (ID, reset, full scaling, the picture, then global current and normal operation), Adafruit's
// pixel map and colour order, bar and text rendering, the current limiter, the brightness setting, hot plug (unplug →
// missing → replug → started again), shutdown on removal, the scan's detect hook, the I2C address list for scan
// matches, and resource and rail budget checks next to JSON drivers.
#include <string.h>

#include "base/json.h"
#include "driver/drv_registry.h"
#include "embedded_assets.h"
#include "fake_i2c.h"
#include "fake_is31fl3741.h"
#include "graph/catalog.h"
#include "graph/iosched.h"
#include "graph/runtime.h"
#include "graph_env.h"
#include "hal_host.h"
#include "services/gfx.h"
#include "services/i2cbus.h"
#include "test_env.h"
#include "unity.h"

#define HEAD "{'caznic':1,'id':'t','name':'T',"

enum { kW = 13, kH = 9, kLeds = 351, kAddr = 0x30 };

// ---------------------------------------------------------------- the board, written down independently

// Adafruit_IS31FL3741_QT::drawPixel with the default colour order (BGR): LED of channel t_c (0 R, 1 G, 2 B).
static int ledOf( int t_x, int t_y, int t_c ) {

  static const int kRowmap[kH] = { 8, 5, 4, 3, 2, 1, 0, 7, 6 };
  static const int kPlain[3]   = { 2, 1, 0 };  // R, G, B offsets in even columns
  static const int kRemap[3]   = { 2, 0, 1 };  // Adafruit's remap[] for odd columns and column 12
  int              y           = kRowmap[t_y];
  int              offset      = ( t_x + ( t_x < 10 ? y * 10 : 80 + y * 3 ) ) * 3;
  bool             odd         = ( t_x & 1 ) || 12 == t_x;
  return offset + ( odd ? kRemap[kPlain[t_c]] : kPlain[t_c] );
}

static fake_is31_t   s_m;
static uint64_t s_nextTickUs;

static uint8_t pwm( int t_led ) { return t_led < 180 ? s_m.regs[0][t_led] : s_m.regs[1][t_led - 180]; }

static uint32_t pixel( int t_x, int t_y ) {

  return (uint32_t)pwm( ledOf( t_x, t_y, 0 ) ) << 16 | (uint32_t)pwm( ledOf( t_x, t_y, 1 ) ) << 8 |
         pwm( ledOf( t_x, t_y, 2 ) );
}

static int litLeds( void ) {

  int n = 0;
  for ( int k = 0; k < kLeds; ++k ) {

    n += pwm( k ) > 0;
  }
  return n;
}

// Current estimate from the registers (datasheet: I_OUT = 383 / R_ISET × GCC / 256 × SL / 256, R_ISET 2.2 kΩ, GCC 24,
// SL 0xFF; a row is lit 32 of 324 µs). Scan row of an LED: SW1–SW9 × CS1–CS30 in rows of 30, then CS31–CS39 × 9.
static const float kSinkMa = 383.0f / 2.2f * 24.0f / 256.0f * 255.0f / 256.0f;

static float averageMa( void ) {

  uint32_t sum = 0;
  for ( int k = 0; k < kLeds; ++k ) {

    sum += pwm( k );
  }
  return (float)sum / 256.0f * kSinkMa * 32.0f / 324.0f;
}

static float busiestRowMa( void ) {

  uint32_t rows[kH] = { 0 };
  for ( int k = 0; k < kLeds; ++k ) {

    rows[k < 270 ? k / 30 : ( k - 270 ) / 9] += pwm( k );
  }
  uint32_t max = 0;
  for ( int r = 0; r < kH; ++r ) {

    max = rows[r] > max ? rows[r] : max;
  }
  return (float)max / 256.0f * kSinkMa;
}

// ---------------------------------------------------------------- fixture

void setUp( void ) {

  graphEnvSetUp();
  halHostBoard()->rails[RAIL_3V3_EXT] = true;
  fakeI2cReset();
  i2cbusInit();
  ioschedReset();
  drvRegistryInit();
  memset( &s_m, 0, sizeof s_m );
  s_m.id = kAddr << 1;
  fakeIs31PowerOn( &s_m );
  TEST_ASSERT_TRUE( fakeI2cAdd( -1, kAddr, fakeIs31Xfer, &s_m ) );
  s_nextTickUs = halNowUs();
}

void tearDown( void ) {

  halHostSetI2c( NULL );
  graphEnvTearDown();
  drvRegistryInit();
}

// Runs the control tick every 10 ms and the io scheduler in between, on the virtual clock.
static void runMs( uint32_t t_ms ) {

  uint64_t end = halNowUs() + (uint64_t)t_ms * 1000u;
  while ( halNowUs() < end ) {

    if ( halNowUs() >= s_nextTickUs ) {

      graphEnvTicks( 1 );
      s_nextTickUs += 10000;
    }
    ioschedStep();
    uint64_t now  = halNowUs();
    uint64_t next = s_nextTickUs < end ? s_nextTickUs : end;
    if ( now < next ) {

      halHostAdvanceUs( next - now );
    }
  }
}

static node_ctx_t * node( const char * t_id ) {

  const graph_t * g = runtimeGraph();
  int             k = graphFindNode( g, t_id );
  TEST_ASSERT_TRUE_MESSAGE( k >= 0, t_id );
  return &g->nodes[k];
}

static void load( const char * t_json ) {

  graphEnvLoad( t_json );
  s_nextTickUs = halNowUs() + 10000;
}

// One matrix "m" with the given parameters object.
static void loadMatrix( const char * t_params ) {

  char json[400];
  snprintf( json, sizeof json, HEAD "'nodes':[{'id':'m','type':'is31fl3741','params':%s}],'links':[]}", t_params );
  load( json );
}

static void setBrightness( double t_v ) {

  uint32_t   gen = 0;
  problem_t  items[4];
  problems_t p;
  problemsInit( &p, items, 4 );
  cJSON * v = cJSON_CreateNumber( t_v );
  TEST_ASSERT_EQUAL( ERR_OK, runtimeParam( "m", "brightness", v, &p, &gen ) );
  cJSON_Delete( v );
}

// ---------------------------------------------------------------- tests

static void test_start_sequence( void ) {

  fakeI2cLogClear();
  loadMatrix( "{'mode':'fill','color':'#102030','brightness':100}" );
  runMs( 100 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "m" )->status );
  // the ID is read before anything is written
  const fake_xfer_t * first = fakeI2cLogAt( 0 );
  TEST_ASSERT_EQUAL_HEX8( kAddr, first->addr );
  TEST_ASSERT_EQUAL_UINT8( 1, first->wn );
  TEST_ASSERT_EQUAL_HEX8( 0xFC, first->w[0] );
  TEST_ASSERT_EQUAL_UINT8( 1, first->rn );
  TEST_ASSERT_EQUAL_INT( 1, s_m.resets );
  TEST_ASSERT_EQUAL_INT( 0, s_m.badSelects );  // every page select was unlocked first
  for ( int k = 0; k < 180; ++k ) {

    TEST_ASSERT_EQUAL_HEX8_MESSAGE( 0xFF, s_m.regs[2][k], "scaling page 2" );
  }
  for ( int k = 0; k < 171; ++k ) {

    TEST_ASSERT_EQUAL_HEX8_MESSAGE( 0xFF, s_m.regs[3][k], "scaling page 3" );
  }
  TEST_ASSERT_EQUAL_HEX8( 0x00, s_m.regs[3][171] );   // beyond the last LED nothing is written
  TEST_ASSERT_EQUAL_HEX8( 24, s_m.regs[4][0x01] );    // global current
  TEST_ASSERT_EQUAL_HEX8( 0x01, s_m.regs[4][0x00] );  // 9 scan rows, normal operation
  TEST_ASSERT_EQUAL_HEX8( 0x55, s_m.regs[4][0x02] );  // pull-up / pull-down left at the power-on value
  TEST_ASSERT_EQUAL_INT32( kLeds, s_m.pwmAtRun );     // the whole picture was written before the chip was switched on
  TEST_ASSERT_EQUAL_UINT32( kLeds, s_m.pwmWrites );   // and not again: the first write found nothing changed
}

// Known registers worked out by hand from Adafruit's drawPixel: rowmap[0] = 8, so pixel (0, 0) is LED 3 × 80 = 240
// (page 1, register 60) in the order B, G, R; column 1 is rotated (G, R, B); pixel (12, 8) is row 6, LED
// 3 × (12 + 80 + 18) = 330 (page 1, register 150), rotated; pixel (0, 6) is row 0, LED 0; pixel (10, 4) is row 2,
// LED 3 × (10 + 80 + 6) = 288, not rotated.
static void test_known_pixels_and_colour_order( void ) {

  loadMatrix( "{'mode':'fill','color':'#102030','brightness':100}" );
  runMs( 100 );
  TEST_ASSERT_EQUAL_HEX8( 0x30, s_m.regs[1][60] );
  TEST_ASSERT_EQUAL_HEX8( 0x20, s_m.regs[1][61] );
  TEST_ASSERT_EQUAL_HEX8( 0x10, s_m.regs[1][62] );
  TEST_ASSERT_EQUAL_HEX8( 0x20, s_m.regs[1][63] );
  TEST_ASSERT_EQUAL_HEX8( 0x10, s_m.regs[1][64] );
  TEST_ASSERT_EQUAL_HEX8( 0x30, s_m.regs[1][65] );
  TEST_ASSERT_EQUAL_HEX8( 0x20, s_m.regs[1][150] );
  TEST_ASSERT_EQUAL_HEX8( 0x10, s_m.regs[1][151] );
  TEST_ASSERT_EQUAL_HEX8( 0x30, s_m.regs[1][152] );
  TEST_ASSERT_EQUAL_HEX8( 0x30, s_m.regs[0][0] );
  TEST_ASSERT_EQUAL_HEX8( 0x20, s_m.regs[0][1] );
  TEST_ASSERT_EQUAL_HEX8( 0x10, s_m.regs[0][2] );
  TEST_ASSERT_EQUAL_HEX8( 0x30, s_m.regs[1][108] );
  TEST_ASSERT_EQUAL_HEX8( 0x20, s_m.regs[1][109] );
  TEST_ASSERT_EQUAL_HEX8( 0x10, s_m.regs[1][110] );
  TEST_ASSERT_EQUAL_INT( kLeds, litLeds() );
}

// A bar of 1 … 13 columns: exactly the LEDs of those columns light, every one with its own channel's value.
static void test_bar_columns_follow_the_map( void ) {

  loadMatrix( "{'mode':'bar','color':'#102030','brightness':100}" );
  for ( int k = 0; k < kW; ++k ) {

    char level[16];
    snprintf( level, sizeof level, "%.4f", ( k + 1 ) * 100.0 / kW );
    graphEnvSet( "m.level", level );
    runMs( 60 );
    for ( int x = 0; x < kW; ++x ) {

      for ( int y = 0; y < kH; ++y ) {

        char msg[32];
        snprintf( msg, sizeof msg, "bar %d, pixel %d,%d", k + 1, x, y );
        TEST_ASSERT_EQUAL_HEX32_MESSAGE( x <= k ? 0x102030u : 0u, pixel( x, y ), msg );
      }
    }
    TEST_ASSERT_EQUAL_INT( ( k + 1 ) * kH * 3, litLeds() );
  }
  // half a column at the end of the bar is lit at half strength
  graphEnvSet( "m.level", "50" );
  runMs( 60 );
  TEST_ASSERT_EQUAL_HEX32( 0x102030u, pixel( 5, 4 ) );
  TEST_ASSERT_EQUAL_HEX32( 0x081018u, pixel( 6, 4 ) );
  TEST_ASSERT_EQUAL_HEX32( 0u, pixel( 7, 4 ) );
  TEST_ASSERT_EQUAL_INT( 0, s_m.badSelects );
}

// Text that fits stands still in the middle; every pixel of the glyph is where the 5 × 7 font puts it (rows 1–7).
static void checkGlyph( char t_c, bool t_flip ) {

  const uint8_t * cols = gfxGlyph( t_c );
  for ( int x = 0; x < kW; ++x ) {

    for ( int y = 0; y < kH; ++y ) {

      int  gx  = x - 4, gy = y - 1;
      bool lit = gx >= 0 && gx < 5 && gy >= 0 && gy < 7 && ( cols[gx] & ( 1u << gy ) );
      int  px  = t_flip ? kW - 1 - x : x;
      int  py  = t_flip ? kH - 1 - y : y;
      char msg[40];
      snprintf( msg, sizeof msg, "'%c' pixel %d,%d%s", t_c, x, y, t_flip ? " flipped" : "" );
      TEST_ASSERT_EQUAL_HEX32_MESSAGE( lit ? 0x204060u : 0u, pixel( px, py ), msg );
    }
  }
}

static void test_text_rows_and_flip( void ) {

  loadMatrix( "{'mode':'text','text':'L','color':'#204060','brightness':100}" );
  runMs( 100 );
  checkGlyph( 'L', false );
  load( HEAD "'nodes':[{'id':'m','type':'is31fl3741','params':{'mode':'text','text':'F','color':'#204060',"
             "'brightness':100,'flip':true}}],'links':[]}" );
  runMs( 100 );
  checkGlyph( 'F', true );
}

// "23.5" is 23 pixels wide in the 5 × 7 font but exactly 13 in the compact one: it stands still, nothing is sent
// after the first picture. "HELLO" does not fit at all and scrolls in from the right.
static void test_numbers_stand_still_long_text_scrolls( void ) {

  loadMatrix( "{'mode':'text','text':'23.5','color':'#204060','brightness':100}" );
  runMs( 100 );
  // '2' in columns 0–2 (column bitmap 0x1D in rows 2–6), '.' in column 8 (row 6)
  TEST_ASSERT_EQUAL_HEX32( 0x204060u, pixel( 0, 2 ) );
  TEST_ASSERT_EQUAL_HEX32( 0u, pixel( 0, 3 ) );
  TEST_ASSERT_EQUAL_HEX32( 0x204060u, pixel( 0, 4 ) );
  TEST_ASSERT_EQUAL_HEX32( 0x204060u, pixel( 8, 6 ) );
  TEST_ASSERT_EQUAL_HEX32( 0u, pixel( 8, 5 ) );
  TEST_ASSERT_EQUAL_HEX32( 0u, pixel( 0, 1 ) );  // nothing above or below the compact rows
  TEST_ASSERT_EQUAL_HEX32( 0u, pixel( 0, 7 ) );
  uint32_t writes = s_m.pwmWrites;
  runMs( 2000 );
  TEST_ASSERT_EQUAL_UINT32( writes, s_m.pwmWrites );
  // a temperature with the degree sign fits as well
  graphEnvSet( "m.text", "'21\xC2\xB0'" );
  runMs( 100 );
  writes = s_m.pwmWrites;
  runMs( 1000 );
  TEST_ASSERT_EQUAL_UINT32( writes, s_m.pwmWrites );
  TEST_ASSERT_TRUE( litLeds() > 0 );
  // long text: starts beyond the right edge (dark), moves left at 8 pixels per second
  graphEnvSet( "m.text", "'HELLO'" );
  runMs( 50 );
  TEST_ASSERT_EQUAL_INT( 0, litLeds() );
  runMs( 1000 );
  TEST_ASSERT_TRUE( litLeds() > 0 );
  writes = s_m.pwmWrites;
  runMs( 500 );
  TEST_ASSERT_TRUE( s_m.pwmWrites > writes );
  // only changed register rows are sent: rows 0 and 8 (scan rows SW9 and SW7) stay as they are, so eight or nine
  // scroll steps a second cost less than eight full pictures
  writes = s_m.pwmWrites;
  runMs( 1000 );
  TEST_ASSERT_TRUE( s_m.pwmWrites - writes < 8u * kLeds );
}

// Number: the text's number rounded, 3 × 7 digits centred in rows 1–7; "--" when the text is no number.
static void test_number_mode( void ) {

  loadMatrix( "{'mode':'number','text':'23.5','color':'#204060','brightness':100}" );
  runMs( 100 );
  // "24" is 7 pixels wide: '2' in columns 3–5, '4' in columns 7–9
  TEST_ASSERT_EQUAL_HEX32( 0x204060u, pixel( 3, 1 ) );   // '2' column 0x79: rows 1, 4, 5, 6, 7
  TEST_ASSERT_EQUAL_HEX32( 0u, pixel( 3, 2 ) );
  TEST_ASSERT_EQUAL_HEX32( 0x204060u, pixel( 3, 7 ) );
  TEST_ASSERT_EQUAL_HEX32( 0x204060u, pixel( 9, 1 ) );   // '4' last column 0x7F: rows 1–7
  TEST_ASSERT_EQUAL_HEX32( 0x204060u, pixel( 9, 7 ) );
  TEST_ASSERT_EQUAL_HEX32( 0u, pixel( 6, 4 ) );          // the gap
  TEST_ASSERT_EQUAL_HEX32( 0u, pixel( 3, 0 ) );          // nothing in rows 0 and 8
  TEST_ASSERT_EQUAL_HEX32( 0u, pixel( 3, 8 ) );
  // three digits fill 11 columns; more are capped at 999
  graphEnvSet( "m.text", "'4711 rpm'" );
  runMs( 60 );
  TEST_ASSERT_EQUAL_HEX32( 0x204060u, pixel( 1, 1 ) );   // '9' first column 0x4F: row 1
  TEST_ASSERT_EQUAL_HEX32( 0x204060u, pixel( 11, 7 ) );  // '9' last column 0x7F: row 7
  TEST_ASSERT_EQUAL_HEX32( 0u, pixel( 0, 1 ) );
  TEST_ASSERT_EQUAL_HEX32( 0u, pixel( 12, 1 ) );
  // negative numbers keep the sign
  graphEnvSet( "m.text", "'-7'" );
  runMs( 60 );
  TEST_ASSERT_EQUAL_HEX32( 0x204060u, pixel( 3, 4 ) );   // '-' in columns 3–5, row 4
  TEST_ASSERT_EQUAL_HEX32( 0u, pixel( 3, 3 ) );
  // no number: two dashes
  graphEnvSet( "m.text", "'ready'" );
  runMs( 60 );
  TEST_ASSERT_EQUAL_HEX32( 0x204060u, pixel( 3, 4 ) );
  TEST_ASSERT_EQUAL_HEX32( 0x204060u, pixel( 7, 4 ) );
  TEST_ASSERT_EQUAL_INT( 6 * 3, litLeds() );
}

// Icon: a 9 × 9 symbol centred (columns 2–10); the battery fills to the level, without a level it is full.
static void test_icon_mode( void ) {

  loadMatrix( "{'mode':'icon','icon':'battery','color':'#204060','brightness':100}" );
  runMs( 100 );
  TEST_ASSERT_EQUAL_HEX32( 0x204060u, pixel( 2, 2 ) );   // the case's top left
  TEST_ASSERT_EQUAL_HEX32( 0x204060u, pixel( 10, 4 ) );  // the pole
  TEST_ASSERT_EQUAL_HEX32( 0x204060u, pixel( 8, 4 ) );   // full: the last inside column is lit
  TEST_ASSERT_EQUAL_HEX32( 0u, pixel( 2, 0 ) );
  graphEnvSet( "m.level", "50" );
  runMs( 60 );
  TEST_ASSERT_EQUAL_HEX32( 0x204060u, pixel( 3, 4 ) );   // half: inside columns 1–3 lit …
  TEST_ASSERT_EQUAL_HEX32( 0x204060u, pixel( 5, 4 ) );
  TEST_ASSERT_EQUAL_HEX32( 0u, pixel( 6, 4 ) );          // … 4–6 dark
  TEST_ASSERT_EQUAL_HEX32( 0u, pixel( 8, 4 ) );
  load( HEAD "'nodes':[{'id':'m','type':'is31fl3741','params':{'mode':'icon','icon':'warning','color':'#204060',"
             "'brightness':100}}],'links':[]}" );
  runMs( 100 );
  TEST_ASSERT_EQUAL_HEX32( 0x204060u, pixel( 6, 0 ) );   // the tip
  for ( int x = 2; x <= 10; ++x ) {

    TEST_ASSERT_EQUAL_HEX32( 0x204060u, pixel( x, 8 ) );  // the base
  }
  TEST_ASSERT_EQUAL_HEX32( 0u, pixel( 1, 8 ) );
  graphEnvSet( "m.on", "false" );
  runMs( 60 );
  TEST_ASSERT_EQUAL_INT( 0, litLeds() );
}

// Full white would draw 564 mA on average: the frame is dimmed evenly to the 100 mA budget.
static void test_current_limit_average( void ) {

  loadMatrix( "{'mode':'fill','color':'#FFFFFF','brightness':100}" );
  runMs( 100 );
  float avg = averageMa();
  TEST_ASSERT_TRUE_MESSAGE( avg <= 100.0f, "average above budget" );
  TEST_ASSERT_TRUE_MESSAGE( avg > 95.0f, "dimmed more than needed" );
  uint8_t v = pwm( 0 );
  TEST_ASSERT_TRUE( v > 0 && v < 255 );
  for ( int k = 0; k < kLeds; ++k ) {

    TEST_ASSERT_EQUAL_HEX8( v, pwm( k ) );  // evenly
  }
  TEST_ASSERT_TRUE( busiestRowMa() <= 250.0f );
}

// A white line across a row: little on average, but all sinks of one scan row at once – the row budget dims it.
static void test_current_limit_busiest_row( void ) {

  loadMatrix( "{'mode':'text','text':'------','color':'#FFFFFF','brightness':100}" );
  runMs( 1600 );  // scrolled in far enough to light ten pixels of the row
  TEST_ASSERT_TRUE( litLeds() >= 27 );
  float row = busiestRowMa();
  TEST_ASSERT_TRUE_MESSAGE( row <= 250.0f, "row above budget" );
  TEST_ASSERT_TRUE_MESSAGE( row > 200.0f, "dimmed more than needed" );
  TEST_ASSERT_TRUE( averageMa() < 100.0f );
}

static void test_brightness_setting_is_live( void ) {

  loadMatrix( "{'mode':'fill','color':'#FF0000','brightness':50}" );
  runMs( 100 );
  TEST_ASSERT_EQUAL_HEX32( 0x800000u, pixel( 3, 3 ) );
  uint32_t gen = runtimeGeneration();
  setBrightness( 20 );
  runMs( 100 );
  TEST_ASSERT_EQUAL_HEX32( 0x330000u, pixel( 3, 3 ) );
  TEST_ASSERT_EQUAL_UINT32( gen, runtimeGeneration() );  // no rebuild
  TEST_ASSERT_EQUAL_INT( 1, s_m.resets );                // no restart of the chip
}

// `on` false, or an invalid colour or level: dark, the chip stays on.
static void test_off_and_invalid_inputs_are_dark( void ) {

  loadMatrix( "{'mode':'fill','color':'#102030','brightness':100}" );
  runMs( 100 );
  TEST_ASSERT_EQUAL_INT( kLeds, litLeds() );
  graphEnvSet( "m.on", "false" );
  runMs( 60 );
  TEST_ASSERT_EQUAL_INT( 0, litLeds() );
  TEST_ASSERT_EQUAL_HEX8( 0x01, s_m.regs[4][0x00] );
  graphEnvSet( "m.on", "true" );
  runMs( 60 );
  TEST_ASSERT_EQUAL_INT( kLeds, litLeds() );
  graphEnvSet( "m.color", "null" );
  runMs( 60 );
  TEST_ASSERT_EQUAL_INT( 0, litLeds() );
  graphEnvSet( "m.color", "'#102030'" );
  graphEnvSet( "m.level", "null" );
  runMs( 60 );
  TEST_ASSERT_EQUAL_INT( 0, litLeds() );
  graphEnvSet( "m.level", "25" );
  runMs( 60 );
  TEST_ASSERT_EQUAL_HEX32( 0x04080Cu, pixel( 0, 0 ) );  // fill: the level dims the colour
}

static void test_unplug_missing_replug_starts_again( void ) {

  loadMatrix( "{'mode':'fill','color':'#102030','brightness':100}" );
  runMs( 100 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "m" )->status );
  fakeI2cSetPresent( -1, kAddr, false );
  runMs( 1200 );  // the idle probe fails, the check 10 ms later too, the re-check 0.5 s after that
  TEST_ASSERT_EQUAL_UINT8( NODE_MISSING, node( "m" )->status );
  TEST_ASSERT_TRUE( node( "m" )->hasErr );
  TEST_ASSERT_EQUAL_STRING( "no answer from 0x30", node( "m" )->err.msg );
  // replugged: the chip comes back with power-on registers and is started again within the 1 s retry
  fakeIs31PowerOn( &s_m );
  fakeI2cSetPresent( -1, kAddr, true );
  runMs( 1100 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "m" )->status );
  TEST_ASSERT_FALSE( node( "m" )->hasErr );
  TEST_ASSERT_EQUAL_INT( 1, s_m.resets );
  TEST_ASSERT_EQUAL_HEX8( 0x01, s_m.regs[4][0x00] );
  TEST_ASSERT_EQUAL_HEX8( 24, s_m.regs[4][0x01] );
  TEST_ASSERT_EQUAL_HEX8( 0xFF, s_m.regs[3][170] );
  TEST_ASSERT_EQUAL_INT( kLeds, litLeds() );
  TEST_ASSERT_EQUAL_HEX32( 0x102030u, pixel( 12, 8 ) );
}

// A loose cable: gone for less than the missing time, back with power-on registers. The start sequence runs before
// anything else, so the chip does not stay in shutdown with empty scaling registers.
static void test_quick_replug_starts_again( void ) {

  loadMatrix( "{'mode':'fill','color':'#102030','brightness':100}" );
  runMs( 100 );
  fakeI2cSetPresent( -1, kAddr, false );
  for ( int k = 0; k < 600 && !node( "m" )->ioReinit; ++k ) {

    runMs( 1 );
  }
  TEST_ASSERT_TRUE( node( "m" )->ioReinit );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "m" )->status );
  fakeIs31PowerOn( &s_m );
  fakeI2cSetPresent( -1, kAddr, true );
  runMs( 600 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "m" )->status );
  TEST_ASSERT_EQUAL_INT( 1, s_m.resets );
  TEST_ASSERT_EQUAL_HEX8( 0x01, s_m.regs[4][0x00] );
  TEST_ASSERT_EQUAL_INT( kLeds, litLeds() );
}

// Another chip at 0x30 (its 0xFC does not read 0x60): an error, and nothing is written to it.
static void test_other_device_at_the_address( void ) {

  s_m.id = 0x00;
  fakeI2cLogClear();
  loadMatrix( "{'mode':'fill'}" );
  runMs( 100 );
  TEST_ASSERT_EQUAL_UINT8( NODE_ERROR, node( "m" )->status );
  TEST_ASSERT_EQUAL_STRING( "check", node( "m" )->err.code );
  TEST_ASSERT_EQUAL_STRING( "0x30 is not an IS31FL3741 (ID 0x00)", node( "m" )->err.msg );
  for ( size_t k = 0; k < fakeI2cLogCount(); ++k ) {

    const fake_xfer_t * x = fakeI2cLogAt( k );
    TEST_ASSERT_TRUE_MESSAGE( 0 == x->wn || ( 1 == x->wn && 0xFC == x->w[0] ), "wrote to a foreign device" );
  }
  TEST_ASSERT_EQUAL_INT( 0, s_m.resets );
}

// Removed from the configuration: software shutdown, every sink off.
static void test_removal_shuts_the_chip_down( void ) {

  loadMatrix( "{'mode':'fill','color':'#102030'}" );
  runMs( 100 );
  TEST_ASSERT_EQUAL_HEX8( 0x01, s_m.regs[4][0x00] );
  load( HEAD "'nodes':[],'links':[]}" );
  runMs( 30 );
  TEST_ASSERT_EQUAL_HEX8( 0x00, s_m.regs[4][0x00] );
  TEST_ASSERT_EQUAL_INT( 0, s_m.badSelects );
  TEST_ASSERT_FALSE( runtimeSwapPending() );
}

static void test_address_jumper_and_multiplexer( void ) {

  static fake_is31_t second;
  memset( &second, 0, sizeof second );
  second.id = 0x33 << 1;
  fakeIs31PowerOn( &second );
  fakeI2cSetMux( 0x71 );
  TEST_ASSERT_TRUE( fakeI2cAdd( 2, 0x33, fakeIs31Xfer, &second ) );
  load( HEAD "'i2c':{'mux':'0x71'},'nodes':[{'id':'m','type':'is31fl3741','params':{'addr':'0x33','mux_ch':2,"
             "'mode':'fill','color':'#102030','brightness':100}}],'links':[]}" );
  runMs( 100 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "m" )->status );
  TEST_ASSERT_EQUAL_HEX8( 0x01, second.regs[4][0x00] );
  TEST_ASSERT_EQUAL_HEX8( 0x30, second.regs[1][60] );
  TEST_ASSERT_EQUAL_INT( 0, s_m.resets );  // the one at 0x30 on the main segment was left alone
}

// i2c.scan support: the detect hook reads the ID register; the address list comes from the "driver" block.
static void test_detect_and_scan_addresses( void ) {

  const catalog_entry_t * e = catalogFind( "is31fl3741" );
  TEST_ASSERT_NOT_NULL( e );
  TEST_ASSERT_FALSE( e->isDriver );
  TEST_ASSERT_NOT_NULL( e->vt->detect );
  TEST_ASSERT_TRUE( e->vt->detect( -1, kAddr ) );
  TEST_ASSERT_FALSE( e->vt->detect( -1, 0x31 ) );  // nobody there
  s_m.id = 0x00;
  TEST_ASSERT_FALSE( e->vt->detect( -1, kAddr ) );  // another chip
  TEST_ASSERT_EQUAL_INT( 0, s_m.resets );
  TEST_ASSERT_EQUAL_UINT32( 0, s_m.pwmWrites );
  for ( uint8_t a = 0x30; a <= 0x33; ++a ) {

    TEST_ASSERT_TRUE( catalogHasI2cAddr( e, a ) );
  }
  TEST_ASSERT_FALSE( catalogHasI2cAddr( e, 0x34 ) );
  TEST_ASSERT_FALSE( catalogHasI2cAddr( catalogFind( "const_num" ), 0x30 ) );  // no I2C device
  TEST_ASSERT_FALSE( catalogHasI2cAddr( NULL, 0x30 ) );
  TEST_ASSERT_NULL( catalogFind( "const_num" )->vt->detect );
  // the catalog entry carries the driver block for the app (scan matches, rail budget, node id)
  const cJSON * drv = jsonGet( e->json, "driver" );
  TEST_ASSERT_EQUAL_STRING( "is31fl3741", jsonStr( drv, "id", "" ) );
  TEST_ASSERT_EQUAL_INT( 100, (int)jsonNum( jsonGet( drv, "i2c" ), "current_ma", 0 ) );
}

// Next to JSON drivers: the same address is a resource conflict (a NeoSlider also answers at 0x30), and the matrix
// counts towards the 3V3_EXT budget.
static void test_resources_and_rail_budget( void ) {

  TEST_ASSERT_EQUAL_INT( 0, drvRegistryLoadBundled( g_embeddedDrivers, g_embeddedDriverCount, NULL ) );
  const problems_t * p = graphEnvValidate(
    HEAD "'nodes':[{'id':'m','type':'is31fl3741'},{'id':'s','type':'drv:seesaw_neoslider'}],'links':[]}" );
  TEST_ASSERT_TRUE( problemsHasRule( p, "resource" ) );
  TEST_ASSERT_TRUE( p->errors > 0 );
  p = graphEnvValidate( HEAD "'nodes':[{'id':'m','type':'is31fl3741','params':{'addr':'0x31'}},"
                             "{'id':'s','type':'drv:seesaw_neoslider'}],'links':[]}" );
  TEST_ASSERT_FALSE( problemsHasRule( p, "resource" ) );
  TEST_ASSERT_FALSE( problemsHasRule( p, "rail_budget" ) );  // 100 + 45 mA
  p = graphEnvValidate( HEAD "'nodes':[{'id':'a','type':'is31fl3741'},{'id':'b','type':'is31fl3741',"
                             "'params':{'addr':'0x31'}},{'id':'c','type':'is31fl3741','params':{'addr':'0x32'}}],"
                             "'links':[]}" );
  TEST_ASSERT_TRUE( problemsHasRule( p, "rail_budget" ) );  // 300 mA
  TEST_ASSERT_EQUAL_UINT16( 0, p->errors );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_start_sequence );
  RUN_TEST( test_known_pixels_and_colour_order );
  RUN_TEST( test_bar_columns_follow_the_map );
  RUN_TEST( test_text_rows_and_flip );
  RUN_TEST( test_numbers_stand_still_long_text_scrolls );
  RUN_TEST( test_number_mode );
  RUN_TEST( test_icon_mode );
  RUN_TEST( test_current_limit_average );
  RUN_TEST( test_current_limit_busiest_row );
  RUN_TEST( test_brightness_setting_is_live );
  RUN_TEST( test_off_and_invalid_inputs_are_dark );
  RUN_TEST( test_unplug_missing_replug_starts_again );
  RUN_TEST( test_quick_replug_starts_again );
  RUN_TEST( test_other_device_at_the_address );
  RUN_TEST( test_removal_shuts_the_chip_down );
  RUN_TEST( test_address_jumper_and_multiplexer );
  RUN_TEST( test_detect_and_scan_addresses );
  RUN_TEST( test_resources_and_rail_budget );
  return UNITY_END();
}
