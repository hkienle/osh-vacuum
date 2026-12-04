// test_xfer.c – Staged transfers (PLAN §6.3 "Transfer"): uploads in order with CRC check, downloads in chunks, the two
// slots with eviction of downloads, expiry after 30 s, handle rules and the "x" argument. M23: binary uploads up to
// 196608 bytes, per-consumer caps (xferTakeMax), and "have" from the cache of the last consumed module.
#include <string.h>

#include "base/codec.h"
#include "base/json.h"
#include "base/mem.h"
#include "caznic/limits.h"
#include "hal_host.h"
#include "link/xfer.h"
#include "test_env.h"
#include "unity.h"

static int32_t m_live;

void setUp( void ) {

  testEnvBase();
  m_live = memLiveBlocks();
  xferInit();
}

void tearDown( void ) {

  xferShutdown();
  TEST_ASSERT_EQUAL_INT32_MESSAGE( m_live, memLiveBlocks(), "memory blocks leaked" );
}

static char m_b64[( kXferChunk + 2 ) / 3 * 4 + 1];

static const char * b64( const void * t_data, size_t t_n ) {

  m_b64[codecBase64Encode( t_data, t_n, m_b64 )] = 0;
  return m_b64;
}

static uint32_t crcOf( const void * t_data, size_t t_n ) { return codecCrc32( 0, t_data, t_n ); }

static char * offerCopy( const char * t_text ) {

  size_t n   = strlen( t_text );
  char * out = memAlloc( n + 1, MEM_BIG );
  memcpy( out, t_text, n + 1 );
  return out;
}

static void test_upload_in_chunks( void ) {

  static char doc[2500];
  for ( size_t k = 0; k < sizeof doc; ++k ) {

    doc[k] = (char)( 'a' + k % 26 );
  }
  uint32_t x, crc = crcOf( doc, sizeof doc );
  size_t   next = 0;
  TEST_ASSERT_EQUAL( ERR_OK, xferPut( sizeof doc, crc, &x ) );
  TEST_ASSERT_EQUAL( ERR_OK, xferData( x, 0, b64( doc, 1024 ), &next ) );
  TEST_ASSERT_EQUAL( 1024, next );
  TEST_ASSERT_EQUAL( ERR_BAD_ARGS, xferData( x, 0, b64( doc, 1024 ), &next ) );  // out of order
  TEST_ASSERT_EQUAL( ERR_OK, xferData( x, 1024, b64( doc + 1024, 1024 ), &next ) );
  char * text;
  size_t len;
  TEST_ASSERT_EQUAL( ERR_BAD_ARGS, xferTake( x, &text, &len ) );  // not complete yet
  TEST_ASSERT_EQUAL( ERR_TOO_LARGE, xferData( x, 2048, b64( doc, 1000 ), &next ) );
  TEST_ASSERT_EQUAL( ERR_OK, xferData( x, 2048, b64( doc + 2048, 452 ), &next ) );
  TEST_ASSERT_EQUAL( ERR_OK, xferTake( x, &text, &len ) );
  TEST_ASSERT_EQUAL( sizeof doc, len );
  TEST_ASSERT_EQUAL_MEMORY( doc, text, sizeof doc );
  TEST_ASSERT_EQUAL( 0, text[len] );
  memFree( text );
  TEST_ASSERT_EQUAL( ERR_EXPIRED, xferTake( x, &text, &len ) );  // consumed
}

static void test_bad_chunks_and_crc( void ) {

  uint32_t x;
  size_t   next;
  char *   text;
  size_t   len;
  TEST_ASSERT_EQUAL( ERR_OK, xferPut( 3, 0x12345678, &x ) );
  TEST_ASSERT_EQUAL( ERR_BAD_ARGS, xferData( x, 0, "!!!!", &next ) );
  TEST_ASSERT_EQUAL( ERR_OK, xferData( x, 0, "YWJj", &next ) );
  TEST_ASSERT_EQUAL( ERR_CRC, xferTake( x, &text, &len ) );
  TEST_ASSERT_EQUAL( ERR_EXPIRED, xferTake( x, &text, &len ) );  // a damaged upload is dropped too
  TEST_ASSERT_EQUAL( ERR_TOO_LARGE, xferPut( kXferUploadMax + 1, 0, &x ) );
  TEST_ASSERT_EQUAL( ERR_NOT_FOUND, xferData( 999, 0, "YWJj", &next ) );
  TEST_ASSERT_EQUAL( ERR_NOT_FOUND, xferDrop( 0 ) );
}

static void test_download( void ) {

  uint32_t x, crc;
  char     out[sizeof m_b64];
  size_t   next;
  bool     done;
  TEST_ASSERT_EQUAL( ERR_OK, xferOffer( offerCopy( "hello world" ), 11, &x, &crc ) );
  TEST_ASSERT_EQUAL_HEX32( crcOf( "hello world", 11 ), crc );
  TEST_ASSERT_EQUAL( ERR_OK, xferRead( x, 6, out, &next, &done ) );
  TEST_ASSERT_EQUAL_STRING( "d29ybGQ=", out );
  TEST_ASSERT_TRUE( done );
  TEST_ASSERT_EQUAL( 11, next );
  TEST_ASSERT_EQUAL( ERR_OK, xferRead( x, 0, out, &next, &done ) );  // any order, again
  TEST_ASSERT_EQUAL( ERR_BAD_ARGS, xferRead( x, 12, out, &next, &done ) );
  size_t n;
  char * text;
  TEST_ASSERT_EQUAL( ERR_BAD_ARGS, xferTake( x, &text, &n ) );  // a download cannot be consumed
  TEST_ASSERT_EQUAL( ERR_OK, xferDrop( x ) );
  TEST_ASSERT_EQUAL( ERR_EXPIRED, xferRead( x, 0, out, &next, &done ) );
  char * big = memAlloc( kXferDownloadMax + 2, MEM_BIG );
  TEST_ASSERT_EQUAL( ERR_TOO_LARGE, xferOffer( big, kXferDownloadMax + 1, &x, &crc ) );  // freed by xferOffer
}

static void test_slots_and_eviction( void ) {

  uint32_t up1, up2, up3, d1, d2, crc;
  char     out[sizeof m_b64];
  size_t   next;
  bool     done;
  TEST_ASSERT_EQUAL( ERR_OK, xferPut( 3, 0, &up1 ) );
  TEST_ASSERT_EQUAL( ERR_OK, xferPut( 3, 0, &up2 ) );
  TEST_ASSERT_EQUAL( ERR_BUSY, xferPut( 3, 0, &up3 ) );  // unfinished uploads are never evicted
  TEST_ASSERT_EQUAL( ERR_BUSY, xferOffer( offerCopy( "x" ), 1, &d1, &crc ) );
  TEST_ASSERT_TRUE( up2 > up1 );
  TEST_ASSERT_EQUAL( ERR_OK, xferDrop( up1 ) );
  TEST_ASSERT_EQUAL( ERR_OK, xferDrop( up2 ) );
  TEST_ASSERT_EQUAL( ERR_OK, xferOffer( offerCopy( "one" ), 3, &d1, &crc ) );
  halHostAdvanceUs( 1000 );
  TEST_ASSERT_EQUAL( ERR_OK, xferOffer( offerCopy( "two" ), 3, &d2, &crc ) );
  TEST_ASSERT_EQUAL( ERR_OK, xferRead( d2, 0, out, &next, &done ) );  // d2 finished: evicted first
  halHostAdvanceUs( 1000 );
  TEST_ASSERT_EQUAL( ERR_OK, xferPut( 3, 0, &up3 ) );
  TEST_ASSERT_EQUAL( ERR_EXPIRED, xferRead( d2, 0, out, &next, &done ) );
  TEST_ASSERT_EQUAL( ERR_OK, xferRead( d1, 0, out, &next, &done ) );
  TEST_ASSERT_EQUAL( ERR_OK, xferPut( 3, 0, &up1 ) );  // the remaining download goes too
  TEST_ASSERT_EQUAL( ERR_EXPIRED, xferRead( d1, 0, out, &next, &done ) );
}

static void test_expiry( void ) {

  uint32_t x;
  size_t   next;
  TEST_ASSERT_EQUAL( ERR_OK, xferPut( 6, 0, &x ) );
  halHostAdvanceUs( 29000u * 1000u );
  xferStep();
  TEST_ASSERT_EQUAL( ERR_OK, xferData( x, 0, "YWJj", &next ) );  // access restarts the 30 s
  halHostAdvanceUs( 29000u * 1000u );
  xferStep();
  TEST_ASSERT_EQUAL( ERR_OK, xferData( x, 3, "YWJj", &next ) );
  halHostAdvanceUs( 30001u * 1000u );
  xferStep();
  TEST_ASSERT_EQUAL( ERR_EXPIRED, xferData( x, 6, "YWJj", &next ) );
}

static void test_handle_argument( void ) {

  uint32_t x = 0;
  cJSON *  a = cJSON_Parse( "{\"x\":7}" );
  TEST_ASSERT_TRUE( xferHandleArg( a, &x ) );
  TEST_ASSERT_EQUAL( 7, x );
  cJSON_Delete( a );
  a = cJSON_Parse( "{\"x\":\"12\"}" );
  TEST_ASSERT_TRUE( xferHandleArg( a, &x ) );
  TEST_ASSERT_EQUAL( 12, x );
  cJSON_Delete( a );
  const char * const bad[] = { "{\"x\":0}", "{\"x\":\"12a\"}", "{\"x\":\"\"}", "{\"x\":-1}", "{}", "{\"x\":true}" };
  for ( size_t k = 0; k < sizeof bad / sizeof bad[0]; ++k ) {

    a = cJSON_Parse( bad[k] );
    TEST_ASSERT_FALSE_MESSAGE( xferHandleArg( a, &x ), bad[k] );
    cJSON_Delete( a );
  }
}

// Uploads t_n bytes in chunks; returns the handle.
static uint32_t upload( const uint8_t * t_data, size_t t_n ) {

  uint32_t x    = 0;
  size_t   next = 0;
  TEST_ASSERT_EQUAL( ERR_OK, xferPut( t_n, crcOf( t_data, t_n ), &x ) );
  for ( size_t off = 0; off < t_n; off += kXferChunk ) {

    size_t n = t_n - off < kXferChunk ? t_n - off : kXferChunk;
    TEST_ASSERT_EQUAL( ERR_OK, xferData( x, off, b64( t_data + off, n ), &next ) );
  }
  return x;
}

static void test_binary_uploads_and_caps( void ) {

  TEST_ASSERT_EQUAL_INT( 196608, kXferUploadMax );
  static uint8_t data[3000];
  for ( size_t k = 0; k < sizeof data; ++k ) {

    data[k] = (uint8_t)( k * 7 );  // zeros included
  }
  uint32_t x    = upload( data, sizeof data );
  char *   text = NULL;
  size_t   len  = 0;
  TEST_ASSERT_EQUAL( ERR_TOO_LARGE, xferTakeMax( x, sizeof data - 1, &text, &len ) );
  TEST_ASSERT_EQUAL( ERR_EXPIRED, xferTake( x, &text, &len ) );  // the slot is freed (a used handle)
  x = upload( data, sizeof data );
  TEST_ASSERT_EQUAL( ERR_OK, xferTakeMax( x, sizeof data, &text, &len ) );
  TEST_ASSERT_EQUAL_size_t( sizeof data, len );
  TEST_ASSERT_EQUAL_MEMORY( data, text, sizeof data );
  memFree( text );
  TEST_ASSERT_EQUAL( ERR_OK, xferPut( kXferUploadMax, 0, &x ) );  // the largest module fits
  TEST_ASSERT_EQUAL( ERR_OK, xferDrop( x ) );
}

static void test_have_from_cache( void ) {

  static const uint8_t mod[] = { 0x00, 0x61, 0x73, 0x6D, 0x01, 0x00, 0x00, 0x00, 0x00, 0x2A };
  char                 sha[kSha256Hex + 1];
  uint32_t             x    = 0;
  bool                 have = true;
  codecSha256Hex( mod, sizeof mod, sha );
  TEST_ASSERT_EQUAL( ERR_OK, xferPutHave( sizeof mod, crcOf( mod, sizeof mod ), sha, &x, &have ) );
  TEST_ASSERT_FALSE( have );  // nothing kept yet
  TEST_ASSERT_EQUAL( ERR_OK, xferDrop( x ) );
  xferCacheKeep( mod, sizeof mod );
  TEST_ASSERT_EQUAL( ERR_OK, xferPutHave( sizeof mod, crcOf( mod, sizeof mod ), sha, &x, &have ) );
  TEST_ASSERT_TRUE( have );
  char * text = NULL;
  size_t len  = 0;
  TEST_ASSERT_EQUAL( ERR_OK, xferTake( x, &text, &len ) );  // complete without xferData
  TEST_ASSERT_EQUAL_size_t( sizeof mod, len );
  TEST_ASSERT_EQUAL_MEMORY( mod, text, sizeof mod );
  memFree( text );
  // size, CRC and hash must all match
  TEST_ASSERT_EQUAL( ERR_OK, xferPutHave( sizeof mod + 1, crcOf( mod, sizeof mod ), sha, &x, &have ) );
  TEST_ASSERT_FALSE( have );
  TEST_ASSERT_EQUAL( ERR_OK, xferDrop( x ) );
  TEST_ASSERT_EQUAL( ERR_OK, xferPutHave( sizeof mod, crcOf( mod, sizeof mod ) ^ 1u, sha, &x, &have ) );
  TEST_ASSERT_FALSE( have );
  TEST_ASSERT_EQUAL( ERR_OK, xferDrop( x ) );
  TEST_ASSERT_EQUAL( ERR_OK, xferPutHave( sizeof mod, crcOf( mod, sizeof mod ), NULL, &x, &have ) );
  TEST_ASSERT_FALSE( have );
  TEST_ASSERT_EQUAL( ERR_OK, xferDrop( x ) );
  sha[0] = '0' == sha[0] ? '1' : '0';
  TEST_ASSERT_EQUAL( ERR_OK, xferPutHave( sizeof mod, crcOf( mod, sizeof mod ), sha, &x, &have ) );
  TEST_ASSERT_FALSE( have );
  TEST_ASSERT_EQUAL( ERR_OK, xferDrop( x ) );
  static const uint8_t other[] = { 1, 2, 3 };
  xferCacheKeep( other, sizeof other );  // one entry: the newest replaces it
  codecSha256Hex( mod, sizeof mod, sha );
  TEST_ASSERT_EQUAL( ERR_OK, xferPutHave( sizeof mod, crcOf( mod, sizeof mod ), sha, &x, &have ) );
  TEST_ASSERT_FALSE( have );
  TEST_ASSERT_EQUAL( ERR_OK, xferDrop( x ) );
}

static void test_handle_value( void ) {

  uint32_t x = 0;
  cJSON *  v = cJSON_CreateNumber( 5 );
  TEST_ASSERT_TRUE( xferHandleValue( v, &x ) );
  TEST_ASSERT_EQUAL( 5, x );
  cJSON_Delete( v );
  v = cJSON_CreateString( "9" );
  TEST_ASSERT_TRUE( xferHandleValue( v, &x ) );
  TEST_ASSERT_EQUAL( 9, x );
  cJSON_Delete( v );
  TEST_ASSERT_FALSE( xferHandleValue( NULL, &x ) );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_binary_uploads_and_caps );
  RUN_TEST( test_have_from_cache );
  RUN_TEST( test_handle_value );
  RUN_TEST( test_upload_in_chunks );
  RUN_TEST( test_bad_chunks_and_crc );
  RUN_TEST( test_download );
  RUN_TEST( test_slots_and_eviction );
  RUN_TEST( test_expiry );
  RUN_TEST( test_handle_argument );
  return UNITY_END();
}
