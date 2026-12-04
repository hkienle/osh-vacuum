// test_sha256.c – SHA-256 of base/codec (M23 contract §2.4): the FIPS 180-2 example vectors, chunked updates across
// block boundaries, the hex form manifests use, and the checked-in t_sum module against its manifest.
#include <string.h>

#include "base/codec.h"
#include "base/json.h"
#include "base/mem.h"
#include "test_env.h"
#include "unity.h"

void setUp( void ) { testEnvBase(); }

void tearDown( void ) {}

static const char kAbc[]   = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
static const char kEmpty[] = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855";
static const char k448[]   = "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1";
static const char kMillion[] = "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0";
static const char kTwoBlocks[] = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";

static void expectHex( const char * t_want, const void * t_data, size_t t_n ) {

  char hex[kSha256Hex + 1];
  codecSha256Hex( t_data, t_n, hex );
  TEST_ASSERT_EQUAL_STRING( t_want, hex );
}

static void test_fips_one_block( void ) { expectHex( kAbc, "abc", 3 ); }

static void test_fips_empty( void ) { expectHex( kEmpty, "", 0 ); }

static void test_fips_two_blocks( void ) { expectHex( k448, kTwoBlocks, strlen( kTwoBlocks ) ); }

// One million 'a' in uneven chunks, so updates straddle the 64-byte blocks.
static void test_fips_million_a( void ) {

  static uint8_t chunk[997];
  memset( chunk, 'a', sizeof chunk );
  codec_sha256_t s;
  codecSha256Init( &s );
  size_t left = 1000000;
  while ( left ) {

    size_t n = left < sizeof chunk ? left : sizeof chunk;
    codecSha256Update( &s, chunk, n );
    left -= n;
  }
  uint8_t out[kSha256Bytes];
  codecSha256Final( &s, out );
  char hex[kSha256Hex + 1];
  for ( int k = 0; k < kSha256Bytes; ++k ) {

    static const char kDigits[] = "0123456789abcdef";
    hex[2 * k]     = kDigits[out[k] >> 4];
    hex[2 * k + 1] = kDigits[out[k] & 15];
  }
  hex[kSha256Hex] = 0;
  TEST_ASSERT_EQUAL_STRING( kMillion, hex );
}

// Every split of the two-block message gives the same digest (padding at 55, 56 and 64 bytes included).
static void test_split_updates_agree( void ) {

  size_t  n = strlen( kTwoBlocks );
  uint8_t whole[kSha256Bytes];
  codecSha256( kTwoBlocks, n, whole );
  for ( size_t cut = 0; cut <= n; ++cut ) {

    codec_sha256_t s;
    uint8_t        out[kSha256Bytes];
    codecSha256Init( &s );
    codecSha256Update( &s, kTwoBlocks, cut );
    codecSha256Update( &s, kTwoBlocks + cut, n - cut );
    codecSha256Final( &s, out );
    TEST_ASSERT_EQUAL_MEMORY( whole, out, kSha256Bytes );
  }
  for ( size_t len = 54; len <= 66; ++len ) {  // lengths around the padding boundary differ from each other

    uint8_t a[kSha256Bytes], b[kSha256Bytes];
    static const char kA[80] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
    codecSha256( kA, len, a );
    codecSha256( kA, len + 1, b );
    TEST_ASSERT_FALSE( 0 == memcmp( a, b, kSha256Bytes ) );
  }
}

static void test_hex_valid( void ) {

  TEST_ASSERT_TRUE( codecSha256HexValid( kAbc ) );
  TEST_ASSERT_FALSE( codecSha256HexValid( NULL ) );
  TEST_ASSERT_FALSE( codecSha256HexValid( "" ) );
  TEST_ASSERT_FALSE( codecSha256HexValid( "ba7816bf" ) );
  char upper[kSha256Hex + 1];
  strcpy( upper, kAbc );
  upper[0] = 'B';
  TEST_ASSERT_FALSE( codecSha256HexValid( upper ) );  // manifests and the protocol use lower case only
  upper[0] = 'g';
  TEST_ASSERT_FALSE( codecSha256HexValid( upper ) );
  char longer[kSha256Hex + 2];
  strcpy( longer, kAbc );
  strcat( longer, "0" );
  TEST_ASSERT_FALSE( codecSha256HexValid( longer ) );
}

// The checked-in fixture module is what its manifest names (C's own artifact, §2.12).
static void test_t_sum_module_matches_manifest( void ) {

  size_t   wasmLen, jsonLen;
  char *   wasm = testReadFile( "sim/tests/packages/t_sum/t_sum.wasm", &wasmLen );
  char *   json = testReadFile( "sim/tests/packages/t_sum/driver.json", &jsonLen );
  cJSON *  root = cJSON_ParseWithLength( json, jsonLen );
  char     hex[kSha256Hex + 1];
  codecSha256Hex( wasm, wasmLen, hex );
  TEST_ASSERT_EQUAL_STRING( jsonStr( jsonGet( root, "code" ), "wasm_sha256", "" ), hex );
  cJSON_Delete( root );
  memFree( wasm );
  memFree( json );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_fips_one_block );
  RUN_TEST( test_fips_empty );
  RUN_TEST( test_fips_two_blocks );
  RUN_TEST( test_fips_million_a );
  RUN_TEST( test_split_updates_agree );
  RUN_TEST( test_hex_valid );
  RUN_TEST( test_t_sum_module_matches_manifest );
  return UNITY_END();
}
