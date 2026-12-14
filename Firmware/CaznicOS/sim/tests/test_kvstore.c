// test_kvstore.c – The stores of code packages (M23 contract §2.5) on the booted simulated device: keys and limits,
// shared opens, scratch stores, /kv/<id>.json as {key: base64}, the 10 s write pacing, flush, remove, the factory
// reset freeze and the slot limit.
#include <string.h>

#include "base/json.h"
#include "base/mem.h"
#include "caznic_driver.h"
#include "services/kvstore.h"
#include "services/storage.h"
#include "sim_harness.h"
#include "test_env.h"
#include "unity.h"

void setUp( void ) { harnessSetUp(); }

void tearDown( void ) { harnessTearDown(); }

// The stored file of t_id as text (memAlloc), NULL when there is none.
static char * fileOf( const char * t_id ) {

  char * text = NULL;
  size_t len  = 0;
  return ERR_OK == storageRead( kStorageKvDir, t_id, 8192, &text, &len ) ? text : NULL;
}

static int32_t setStr( kv_store_t * t_s, const char * t_key, const char * t_value ) {

  return kvstoreSet( t_s, t_key, (const uint8_t *)t_value, (uint32_t)strlen( t_value ) );
}

static void test_keys( void ) {

  TEST_ASSERT_TRUE( kvstoreKeyValid( "a" ) );
  TEST_ASSERT_TRUE( kvstoreKeyValid( "last_count_9" ) );
  TEST_ASSERT_TRUE( kvstoreKeyValid( "abcdefghijklmno" ) );  // 15
  TEST_ASSERT_FALSE( kvstoreKeyValid( "abcdefghijklmnop" ) );
  TEST_ASSERT_FALSE( kvstoreKeyValid( "" ) );
  TEST_ASSERT_FALSE( kvstoreKeyValid( NULL ) );
  TEST_ASSERT_FALSE( kvstoreKeyValid( "Last" ) );
  TEST_ASSERT_FALSE( kvstoreKeyValid( "a-b" ) );
  TEST_ASSERT_FALSE( kvstoreKeyValid( "a b" ) );
  kv_store_t * s = kvstoreOpen( "pkg" );
  TEST_ASSERT_NOT_NULL( s );
  TEST_ASSERT_EQUAL_INT32( CZ_ERR_ARGS, setStr( s, "Bad", "x" ) );
  TEST_ASSERT_EQUAL_INT32( CZ_ERR_ARGS, kvstoreGet( s, "bad key", NULL, 0 ) );
  TEST_ASSERT_EQUAL_INT32( CZ_ERR_ARGS, kvstoreSet( s, "k", NULL, 3 ) );
  kvstoreClose( s );
}

static void test_get_set_replace( void ) {

  kv_store_t * s = kvstoreOpen( "pkg" );
  uint8_t      buf[8];
  TEST_ASSERT_EQUAL_INT32( CZ_ERR_NOT_FOUND, kvstoreGet( s, "last", buf, sizeof buf ) );
  TEST_ASSERT_EQUAL_INT32( CZ_OK, setStr( s, "last", "hello world" ) );
  TEST_ASSERT_EQUAL_INT32( 11, kvstoreGet( s, "last", buf, 4 ) );  // the full length, at most the cap copied
  TEST_ASSERT_EQUAL_MEMORY( "hell", buf, 4 );
  TEST_ASSERT_EQUAL_INT32( 11, kvstoreGet( s, "last", NULL, 0 ) );
  TEST_ASSERT_EQUAL_INT32( CZ_OK, setStr( s, "other", "abc" ) );
  TEST_ASSERT_EQUAL_INT32( CZ_OK, setStr( s, "last", "hi" ) );  // replacing compacts the data
  TEST_ASSERT_EQUAL_UINT32( 5, kvstoreUsed( s ) );
  TEST_ASSERT_EQUAL_INT32( 3, kvstoreGet( s, "other", buf, sizeof buf ) );
  TEST_ASSERT_EQUAL_MEMORY( "abc", buf, 3 );
  TEST_ASSERT_EQUAL_INT32( 2, kvstoreGet( s, "last", buf, sizeof buf ) );
  TEST_ASSERT_EQUAL_INT32( CZ_OK, kvstoreSet( s, "empty", NULL, 0 ) );
  TEST_ASSERT_EQUAL_INT32( 0, kvstoreGet( s, "empty", buf, sizeof buf ) );
  kvstoreClose( s );
}

static void test_limits( void ) {

  static uint8_t big[kKvBytesMax + 1];
  kv_store_t *   s = kvstoreOpen( "pkg" );
  TEST_ASSERT_EQUAL_INT32( CZ_ERR_NOSPACE, kvstoreSet( s, "big", big, kKvBytesMax + 1 ) );
  TEST_ASSERT_EQUAL_INT32( CZ_OK, kvstoreSet( s, "big", big, kKvBytesMax - 10 ) );
  TEST_ASSERT_EQUAL_INT32( CZ_ERR_NOSPACE, kvstoreSet( s, "more", big, 11 ) );
  TEST_ASSERT_EQUAL_INT32( CZ_OK, kvstoreSet( s, "more", big, 10 ) );
  TEST_ASSERT_EQUAL_INT32( CZ_ERR_NOSPACE, kvstoreSet( s, "more", big, 11 ) );  // the old value stays
  TEST_ASSERT_EQUAL_INT32( 10, kvstoreGet( s, "more", NULL, 0 ) );
  TEST_ASSERT_EQUAL_INT32( CZ_OK, kvstoreSet( s, "big", big, 0 ) );
  char key[8];
  for ( int k = 2; k < kKvKeysMax; ++k ) {

    snprintf( key, sizeof key, "k%d", k );
    TEST_ASSERT_EQUAL_INT32( CZ_OK, kvstoreSet( s, key, big, 1 ) );
  }
  TEST_ASSERT_EQUAL_INT32( CZ_ERR_NOSPACE, kvstoreSet( s, "one_more", big, 1 ) );  // kKvKeysMax keys
  TEST_ASSERT_EQUAL_INT32( CZ_OK, kvstoreSet( s, "k2", big, 2 ) );                // an existing key may change
  kvstoreClose( s );
}

static void test_opens_share_one_store( void ) {

  int          before = kvstoreCount();
  kv_store_t * a      = kvstoreOpen( "pkg" );
  kv_store_t * b      = kvstoreOpen( "pkg" );
  TEST_ASSERT_EQUAL_PTR( a, b );
  TEST_ASSERT_EQUAL_INT( before + 1, kvstoreCount() );
  setStr( a, "n", "1" );
  TEST_ASSERT_EQUAL_INT32( 1, kvstoreGet( b, "n", NULL, 0 ) );
  kvstoreClose( a );
  kvstoreClose( b );
  TEST_ASSERT_EQUAL_INT( before + 1, kvstoreCount() );  // changed: stays until it is written
  kvstoreFlush();
  TEST_ASSERT_EQUAL_INT( before, kvstoreCount() );
  kv_store_t * c = kvstoreOpen( "pkg" );  // read back from the file
  TEST_ASSERT_EQUAL_INT32( 1, kvstoreGet( c, "n", NULL, 0 ) );
  kvstoreClose( c );
  TEST_ASSERT_EQUAL_INT( before, kvstoreCount() );  // unchanged: freed at once
  TEST_ASSERT_NULL( kvstoreOpen( "" ) );
  TEST_ASSERT_NULL( kvstoreOpen( "a_very_long_package_id_x1" ) );
}

static void test_scratch_is_never_written( void ) {

  kv_store_t * s = kvstoreOpenScratch();
  kv_store_t * t = kvstoreOpenScratch();
  TEST_ASSERT_NOT_NULL( s );
  TEST_ASSERT_TRUE( s != t );
  setStr( s, "n", "1" );
  TEST_ASSERT_EQUAL_INT32( CZ_ERR_NOT_FOUND, kvstoreGet( t, "n", NULL, 0 ) );
  kv_store_t * named = kvstoreOpen( "pkg" );
  TEST_ASSERT_EQUAL_INT32( CZ_ERR_NOT_FOUND, kvstoreGet( named, "n", NULL, 0 ) );
  kvstoreClose( named );
  int before = kvstoreCount();
  kvstoreClose( s );
  kvstoreClose( t );
  TEST_ASSERT_EQUAL_INT( before - 2, kvstoreCount() );
  kvstoreFlush();
  char * f = fileOf( "pkg" );
  TEST_ASSERT_NULL( f );
}

static void test_file_format( void ) {

  kv_store_t * s = kvstoreOpen( "pkg" );
  uint8_t      bin[3] = { 0x00, 0xFF, 0x10 };
  kvstoreSet( s, "raw", bin, 3 );
  setStr( s, "txt", "hi" );
  kvstoreFlush();
  char * text = fileOf( "pkg" );
  TEST_ASSERT_NOT_NULL( text );
  cJSON * doc = cJSON_Parse( text );
  TEST_ASSERT_EQUAL_STRING( "AP8Q", jsonStr( doc, "raw", "" ) );
  TEST_ASSERT_EQUAL_STRING( "aGk=", jsonStr( doc, "txt", "" ) );
  cJSON_Delete( doc );
  memFree( text );
  kvstoreClose( s );
  // a damaged file and bad entries give what can be read
  const char * damaged = "{\"ok\":\"aGk=\",\"Bad\":\"aGk=\",\"num\":5,\"b64\":\"!!\"}";
  TEST_ASSERT_EQUAL( ERR_OK, storageWrite( kStorageKvDir, "other", damaged, strlen( damaged ) ) );
  kv_store_t * o = kvstoreOpen( "other" );
  TEST_ASSERT_EQUAL_INT32( 2, kvstoreGet( o, "ok", NULL, 0 ) );
  TEST_ASSERT_EQUAL_INT32( CZ_ERR_NOT_FOUND, kvstoreGet( o, "num", NULL, 0 ) );
  TEST_ASSERT_EQUAL_INT32( CZ_ERR_NOT_FOUND, kvstoreGet( o, "b64", NULL, 0 ) );
  kvstoreClose( o );
  TEST_ASSERT_EQUAL( ERR_OK, storageWrite( kStorageKvDir, "other", "not json", 8 ) );
  o = kvstoreOpen( "other" );
  TEST_ASSERT_NOT_NULL( o );
  TEST_ASSERT_EQUAL_UINT32( 0, kvstoreUsed( o ) );
  kvstoreClose( o );
}

// Changed stores are written at most every 10 s, by the link task (harnessRun runs linkStep).
static void test_step_writes_every_10_s( void ) {

  kv_store_t * s = kvstoreOpen( "pkg" );
  uint64_t     t = halNowUs() + 100000000u;
  kvstoreStep( t );
  setStr( s, "n", "1" );
  kvstoreStep( t + 9999000u );
  char * f = fileOf( "pkg" );
  TEST_ASSERT_NULL_MESSAGE( f, "written before 10 s passed" );
  kvstoreStep( t + 10000000u );
  f = fileOf( "pkg" );
  TEST_ASSERT_NOT_NULL( f );
  TEST_ASSERT_NOT_NULL( strstr( f, "\"n\":\"MQ==\"" ) );
  memFree( f );
  setStr( s, "n", "2" );
  harnessRun( 10500 );
  f = fileOf( "pkg" );
  TEST_ASSERT_NOT_NULL( f );
  TEST_ASSERT_NOT_NULL( strstr( f, "\"n\":\"Mg==\"" ) );
  memFree( f );
  kvstoreClose( s );
}

static void test_remove_deletes_ram_and_file( void ) {

  kv_store_t * s = kvstoreOpen( "pkg" );
  setStr( s, "n", "1" );
  kvstoreFlush();
  TEST_ASSERT_EQUAL( ERR_OK, kvstoreRemove( "pkg" ) );
  TEST_ASSERT_EQUAL_INT32( CZ_ERR_NOT_FOUND, kvstoreGet( s, "n", NULL, 0 ) );  // emptied for its user too
  char * f = fileOf( "pkg" );
  TEST_ASSERT_NULL( f );
  kvstoreClose( s );
  kvstoreFlush();
  f = fileOf( "pkg" );
  TEST_ASSERT_NULL( f );
  TEST_ASSERT_EQUAL( ERR_OK, kvstoreRemove( "never_there" ) );
}

static void test_freeze_blocks_writes( void ) {

  kv_store_t * s = kvstoreOpen( "pkg" );
  setStr( s, "n", "1" );
  kvstoreFreeze();
  kvstoreFlush();
  char * f = fileOf( "pkg" );
  TEST_ASSERT_NULL( f );
  TEST_ASSERT_EQUAL_INT32( 1, kvstoreGet( s, "n", NULL, 0 ) );  // still usable in RAM
  kvstoreClose( s );
  kvstoreInit();  // the reboot ends the freeze (and forgets RAM)
  s = kvstoreOpen( "pkg" );
  setStr( s, "n", "2" );
  kvstoreFlush();
  f = fileOf( "pkg" );
  TEST_ASSERT_NOT_NULL( f );
  memFree( f );
  kvstoreClose( s );
}

static void test_slots_run_out( void ) {

  kv_store_t * s[kKvStores];
  char         id[8];
  int          before = kvstoreCount();
  int          k      = 0;
  for ( ; k < kKvStores - before; ++k ) {

    snprintf( id, sizeof id, "p%u", (unsigned)k % 1000u );  // bounded, so GCC sees it fits
    s[k] = kvstoreOpen( id );
    TEST_ASSERT_NOT_NULL( s[k] );
  }
  TEST_ASSERT_NULL( kvstoreOpen( "one_more" ) );
  TEST_ASSERT_NULL( kvstoreOpenScratch() );
  while ( k-- > 0 ) {

    kvstoreClose( s[k] );
  }
  TEST_ASSERT_EQUAL_INT( before, kvstoreCount() );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_keys );
  RUN_TEST( test_get_set_replace );
  RUN_TEST( test_limits );
  RUN_TEST( test_opens_share_one_store );
  RUN_TEST( test_scratch_is_never_written );
  RUN_TEST( test_file_format );
  RUN_TEST( test_step_writes_every_10_s );
  RUN_TEST( test_remove_deletes_ram_and_file );
  RUN_TEST( test_freeze_blocks_writes );
  RUN_TEST( test_slots_run_out );
  return UNITY_END();
}
