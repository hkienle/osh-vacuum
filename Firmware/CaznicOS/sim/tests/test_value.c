// test_value.c – Port values and conversions (PLAN §4.1), plus the other base helpers they build on:
// JSON mapping of values, hex byte strings and templates, CRC-32 / Base64, arena, problem lists, events and log.
#include <math.h>
#include <string.h>

#include "base/arena.h"
#include "base/codec.h"
#include "base/events.h"
#include "base/hexbytes.h"
#include "base/json.h"
#include "base/log.h"
#include "base/mem.h"
#include "base/value.h"
#include "test_env.h"

void setUp( void ) { testEnvBase(); }

void tearDown( void ) {}

static void test_conversion_table( void ) {

  TEST_ASSERT_TRUE( valueConvertible( VAL_BOOL, VAL_NUM ) );
  TEST_ASSERT_TRUE( valueConvertible( VAL_NUM, VAL_BOOL ) );
  TEST_ASSERT_TRUE( valueConvertible( VAL_NUM, VAL_TEXT ) );
  TEST_ASSERT_TRUE( valueConvertible( VAL_BOOL, VAL_TEXT ) );
  TEST_ASSERT_TRUE( valueConvertible( VAL_COLOR, VAL_COLOR ) );
  TEST_ASSERT_FALSE( valueConvertible( VAL_NUM, VAL_COLOR ) );
  TEST_ASSERT_FALSE( valueConvertible( VAL_COLOR, VAL_NUM ) );
  TEST_ASSERT_FALSE( valueConvertible( VAL_TEXT, VAL_NUM ) );
  TEST_ASSERT_FALSE( valueConvertible( VAL_TEXT, VAL_BOOL ) );
}

static void test_convert_values( void ) {

  char        buf[kTextMax + 1];
  value_fmt_t fmt = { .decimals = 1, .unit = "°C" };
  value_t     t   = valueBool( true );
  TEST_ASSERT_EQUAL_FLOAT( 1.0f, valueConvert( &t, VAL_NUM, NULL, buf ).num );
  value_t n = valueNum( 0.5f );
  TEST_ASSERT_TRUE( valueConvert( &n, VAL_BOOL, NULL, buf ).b );
  n = valueNum( 0.49f );
  TEST_ASSERT_FALSE( valueConvert( &n, VAL_BOOL, NULL, buf ).b );
  n           = valueNum( 23.46f );
  value_t txt = valueConvert( &n, VAL_TEXT, &fmt, buf );
  TEST_ASSERT_TRUE( txt.valid );
  TEST_ASSERT_EQUAL_STRING( "23.5 \x7F" "C", txt.text );
  txt = valueConvert( &t, VAL_TEXT, NULL, buf );
  TEST_ASSERT_EQUAL_STRING( "ON", txt.text );
}

static void test_invalid_stays_invalid( void ) {

  char    buf[kTextMax + 1];
  value_t bad = valueInvalid( VAL_NUM );
  TEST_ASSERT_FALSE( valueConvert( &bad, VAL_BOOL, NULL, buf ).valid );
  value_t txt = valueConvert( &bad, VAL_TEXT, NULL, buf );
  TEST_ASSERT_EQUAL_STRING( "--", txt.text );
  TEST_ASSERT_FALSE( valueNum( NAN ).valid );
}

static void test_format_num( void ) {

  char buf[40];
  valueFormatNum( -0.04f, 1, NULL, buf, sizeof buf );
  TEST_ASSERT_EQUAL_STRING( "0.0", buf );  // no negative zero
  valueFormatNum( 1840, 0, "rpm", buf, sizeof buf );
  TEST_ASSERT_EQUAL_STRING( "1840 rpm", buf );
  valueFormatNum( 12.0f, 0, "µT", buf, sizeof buf );
  TEST_ASSERT_EQUAL_STRING( "12 \xC2\xB5T", buf );  // the micro sign stays (Latin-1)
}

static void test_colors_and_text( void ) {

  uint32_t c = 0;
  TEST_ASSERT_TRUE( valueColorParse( "#ff5A00", &c ) );
  TEST_ASSERT_EQUAL_HEX32( 0xFF5A00, c );
  TEST_ASSERT_FALSE( valueColorParse( "FF5A00", &c ) );
  TEST_ASSERT_FALSE( valueColorParse( "#FF5A0G", &c ) );
  char hex[8];
  valueColorFormat( 0x00C853, hex );
  TEST_ASSERT_EQUAL_STRING( "#00C853", hex );
  char internal[16], utf8[32];
  valueTextFromUtf8( "21 °C ✓", internal, sizeof internal );
  TEST_ASSERT_EQUAL_STRING( "21 \x7F" "C ?", internal );
  valueTextToUtf8( internal, utf8, sizeof utf8 );
  TEST_ASSERT_EQUAL_STRING( "21 °C ?", utf8 );
  // Latin-1 and Latin Extended-A stay (UTF-8 inside), greek mu becomes the micro sign, control characters '?'.
  valueTextFromUtf8( "János Łódź", internal, sizeof internal );
  TEST_ASSERT_EQUAL_STRING( "János Łódź", internal );
  valueTextToUtf8( internal, utf8, sizeof utf8 );
  TEST_ASSERT_EQUAL_STRING( "János Łódź", utf8 );
  valueTextFromUtf8( "3 μm\t", internal, sizeof internal );
  TEST_ASSERT_EQUAL_STRING( "3 µm?", internal );
  valueTextFromUtf8( "\xC3", internal, sizeof internal );  // a cut sequence
  TEST_ASSERT_EQUAL_STRING( "?", internal );
  // Truncation never cuts a character: 4 bytes of room hold "Já" (3 bytes), not half of the "á" of "Jáá".
  char small[5];
  TEST_ASSERT_EQUAL_UINT( 3, valueTextFromUtf8( "Jáá", small, sizeof small ) );
  TEST_ASSERT_EQUAL_STRING( "Já", small );
  // Internal text cut by bytes elsewhere: the broken end goes out as '?'.
  valueTextToUtf8( "J\xC3", utf8, sizeof utf8 );
  TEST_ASSERT_EQUAL_STRING( "J?", utf8 );
}

static void test_json_values( void ) {

  value_t v      = valueNum( 0.1f );
  char *  text   = NULL;
  cJSON * j      = jsonFromValue( &v );
  text           = jsonPrint( j );
  TEST_ASSERT_EQUAL_STRING( "0.1", text );
  memFree( text );
  cJSON_Delete( j );
  char   buf[128];
  jbuf_t b;
  jbufInit( &b, buf, sizeof buf );
  value_t vals[4] = { valueColor( 0xFF5A00 ), valueInvalid( VAL_NUM ), valueBool( false ), valueText( "a\"b" ) };
  for ( int k = 0; k < 4; ++k ) {

    jbufValue( &b, &vals[k] );
    jbufRaw( &b, "," );
  }
  TEST_ASSERT_EQUAL_STRING( "\"#FF5A00\",null,false,\"a\\\"b\",", buf );
  char    tb[kTextMax + 1];
  value_t out;
  cJSON * s = cJSON_CreateString( "#00FF00" );
  TEST_ASSERT_TRUE( jsonToValue( s, VAL_COLOR, &out, tb ) );
  TEST_ASSERT_EQUAL_HEX32( 0x00FF00, out.color );
  TEST_ASSERT_FALSE( jsonToValue( s, VAL_NUM, &out, tb ) );
  cJSON_Delete( s );
}

static void test_hexbytes( void ) {

  uint8_t b[8], m[8];
  size_t  n = 0;
  TEST_ASSERT_TRUE( hexParse( "66 66 93 ?? 0a", b, m, sizeof b, &n ) );
  TEST_ASSERT_EQUAL( 5, n );
  TEST_ASSERT_EQUAL_HEX8( 0x0A, b[4] );
  TEST_ASSERT_EQUAL_HEX8( 0x00, m[3] );
  TEST_ASSERT_TRUE( hexParse( "AABB", b, NULL, sizeof b, &n ) );
  TEST_ASSERT_EQUAL( 2, n );
  TEST_ASSERT_FALSE( hexParse( "?? 01", b, NULL, sizeof b, &n ) );
  TEST_ASSERT_FALSE( hexParse( "1", b, NULL, sizeof b, &n ) );
  char s[32];
  hexFormat( (const uint8_t *)"\x01\xAB", 2, s, sizeof s );
  TEST_ASSERT_EQUAL_STRING( "01 AB", s );
}

static void test_templates( void ) {

  const char * tpl = "00 {flip ? 0xA0 : 0xA1} {x:u16be}";
  const char * cur = tpl;
  const char * err = NULL;
  hex_seg_t    seg;
  TEST_ASSERT_EQUAL( 1, hexTemplateNext( &cur, tpl, &seg, &err ) );
  TEST_ASSERT_EQUAL( HEX_SEG_BYTE, seg.kind );
  TEST_ASSERT_EQUAL( 1, hexTemplateNext( &cur, tpl, &seg, &err ) );
  TEST_ASSERT_EQUAL( HEX_SEG_EXPR, seg.kind );
  TEST_ASSERT_EQUAL( HEX_ENC_U8, seg.enc );  // the ternary's colon is not an encoding
  TEST_ASSERT_EQUAL( 18, seg.exprLen );
  TEST_ASSERT_EQUAL( 1, hexTemplateNext( &cur, tpl, &seg, &err ) );
  TEST_ASSERT_EQUAL( HEX_ENC_U16BE, seg.enc );
  TEST_ASSERT_EQUAL( 1, seg.exprLen );
  TEST_ASSERT_EQUAL( 0, hexTemplateNext( &cur, tpl, &seg, &err ) );
  const char * bad = "00 {x";
  cur              = bad;
  hexTemplateNext( &cur, bad, &seg, &err );
  TEST_ASSERT_EQUAL( -1, hexTemplateNext( &cur, bad, &seg, &err ) );
  uint8_t out[4];
  TEST_ASSERT_EQUAL( 4, hexEncode( HEX_ENC_U32LE, 0x11223344, out ) );
  TEST_ASSERT_EQUAL_HEX8( 0x44, out[0] );
}

static void test_codec( void ) {

  TEST_ASSERT_EQUAL_HEX32( 0xCBF43926, codecCrc32( 0, "123456789", 9 ) );
  uint32_t crc = codecCrc32( codecCrc32( 0, "1234", 4 ), "56789", 5 );
  TEST_ASSERT_EQUAL_HEX32( 0xCBF43926, crc );
  char b64[16];
  codecBase64Encode( (const uint8_t *)"abcd", 4, b64 );
  TEST_ASSERT_EQUAL_STRING( "YWJjZA==", b64 );
  uint8_t out[8];
  size_t  n = 0;
  TEST_ASSERT_TRUE( codecBase64Decode( b64, strlen( b64 ), out, sizeof out, &n ) );
  TEST_ASSERT_EQUAL( 4, n );
  TEST_ASSERT_EQUAL_MEMORY( "abcd", out, 4 );
  TEST_ASSERT_FALSE( codecBase64Decode( "YW*j", 4, out, sizeof out, &n ) );
  const char * const bad[] = { "YWJjZA==garbage", "YWJjZA=x", "YWJjZA", "YWJj=A==", "YWJjZA===", "YWJjZB==" };
  for ( size_t k = 0; k < sizeof bad / sizeof bad[0]; ++k ) {

    TEST_ASSERT_FALSE_MESSAGE( codecBase64Decode( bad[k], strlen( bad[k] ), out, sizeof out, &n ), bad[k] );
  }
  TEST_ASSERT_TRUE( codecBase64Decode( "", 0, out, sizeof out, &n ) );
  TEST_ASSERT_EQUAL( 0, n );
  uint32_t v;
  TEST_ASSERT_TRUE( codecHexU32( "CBF43926", &v ) );
  TEST_ASSERT_EQUAL_HEX32( 0xCBF43926, v );
}

static void test_arena_and_problems( void ) {

  arena_t a;
  TEST_ASSERT_TRUE( arenaCreate( &a, 32, MEM_FAST ) );
  TEST_ASSERT_NOT_NULL( arenaAlloc( &a, 20 ) );
  TEST_ASSERT_NULL( arenaAlloc( &a, 20 ) );
  TEST_ASSERT_TRUE( a.failed );
  arenaDestroy( &a );
  problem_t  items[1];
  problems_t list;
  problemsInit( &list, items, 1 );
  problemSetWhere( problemsAdd( &list, SEV_ERROR, "cycle", "x %d", 1 ), "a", NULL, NULL );
  problemsAdd( &list, SEV_WARNING, "no_motor", "y" );
  TEST_ASSERT_EQUAL( 1, list.count );
  TEST_ASSERT_EQUAL( 1, list.dropped );
  TEST_ASSERT_EQUAL( 1, list.warnings );
  TEST_ASSERT_TRUE( problemsHasRule( &list, "cycle" ) );
  TEST_ASSERT_EQUAL_STRING( "a", items[0].node );
}

static void test_events_and_log( void ) {

  logWrite( HAL_LOG_INFO, "hello %d", 7 );
  event_t e;
  TEST_ASSERT_TRUE( eventsTake( &e ) );
  TEST_ASSERT_EQUAL( EVT_LOG, e.kind );
  TEST_ASSERT_EQUAL_STRING( "hello 7", e.msg );
  TEST_ASSERT_FALSE( eventsTake( &e ) );
  char     line[kLogLineMax];
  uint32_t ms;
  TEST_ASSERT_EQUAL( HAL_LOG_INFO, logLine( 0, line, sizeof line, &ms ) );
  TEST_ASSERT_EQUAL_STRING( "hello 7", line );
  for ( int k = 0; k < 60; ++k ) {

    eventsPost( EVT_MOTOR, "running", NULL, 0, 0 );
  }
  TEST_ASSERT_TRUE( eventsDropped() > 0 );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_conversion_table );
  RUN_TEST( test_convert_values );
  RUN_TEST( test_invalid_stays_invalid );
  RUN_TEST( test_format_num );
  RUN_TEST( test_colors_and_text );
  RUN_TEST( test_json_values );
  RUN_TEST( test_hexbytes );
  RUN_TEST( test_templates );
  RUN_TEST( test_codec );
  RUN_TEST( test_arena_and_problems );
  RUN_TEST( test_events_and_log );
  return UNITY_END();
}
