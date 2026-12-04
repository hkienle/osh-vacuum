// test_proto_code.c – The protocol of code packages (M23 contract §2.8) on the simulated device: hello caps, limits
// and code; xfer.put with "have"; drv.check, drv.test, drv.install, drv.list, drv.read (part wasm) and drv.remove
// with t_sum (a real module that also runs natively, so these pass with and without the VM) and every error of
// §2.8; the catalog descriptor; graph.status code. Expectations that depend on the VM branch on vmAvailable().
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/codec.h"
#include "base/json.h"
#include "base/mem.h"
#include "caznic/limits.h"
#include "code_env.h"
#include "link_env.h"
#include "services/storage.h"
#include "sim_harness.h"
#include "test_env.h"
#include "unity.h"
#include "vm/drvvm.h"

#define USB LINK_USB

static char * s_manifest;  // t_sum's driver.json and module
static size_t s_manifestLen;
static char * s_wasm;
static size_t s_wasmLen;

static const char * backendHere( void ) { return vmAvailable() ? "wasm" : "native"; }

static void hello( void ) { cJSON_Delete( linkEnvOk( USB, "{'cmd':'hello','control':true}" ) ); }

void setUp( void ) {

  harnessSetUp();
  codeEnvSetUp();
  linkEnvOpen( USB );
  hello();
  s_manifest = testReadFile( "sim/tests/packages/t_sum/driver.json", &s_manifestLen );
  s_wasm     = testReadFile( "sim/tests/packages/t_sum/t_sum.wasm", &s_wasmLen );
}

// Assertions come last: after a test was ignored (testCodeReady) the first one ends tearDown.
void tearDown( void ) {

  size_t longest = linkEnvLongest( USB );
  memFree( s_manifest );
  memFree( s_wasm );
  codeEnvTearDown();
  harnessTearDown();
  TEST_ASSERT_LESS_THAN_UINT32( kLineMax, longest );
}

static const char * str( const cJSON * t_obj, const char * t_key ) { return jsonStr( t_obj, t_key, "" ); }

static unsigned up( const void * t_data, size_t t_len ) { return linkEnvUpload( USB, t_data, t_len ); }

static unsigned upManifest( void ) { return up( s_manifest, s_manifestLen ); }

static unsigned upWasm( void ) { return up( s_wasm, s_wasmLen ); }

static const char * req( const char * t_fmt, unsigned t_a, unsigned t_b ) {

  static char out[256];
  snprintf( out, sizeof out, t_fmt, t_a, t_b );
  return out;
}

static void reboot( void ) {

  halHostBoard()->bootCounter = 0;
  simDeviceReboot();
  linkEnvOpen( USB );
  hello();
}

static void install( void ) {

  cJSON * r = linkEnvOk( USB, req( "{'cmd':'drv.install','x':%u,'wasm':%u,'force':true}", upManifest(), upWasm() ) );
  TEST_ASSERT_EQUAL_STRING( "t_sum", str( r, "id" ) );
  cJSON_Delete( r );
}

// The drv.list item of t_id (paged with "from"; the caller deletes it), NULL if it is not listed.
static cJSON * listed( const char * t_id ) {

  for ( unsigned from = 0;; ) {

    char json[64];
    snprintf( json, sizeof json, "{'cmd':'drv.list','from':%u}", from );
    cJSON * page = linkEnvOk( USB, json );
    int     n    = cJSON_GetArraySize( page );
    cJSON * it;
    cJSON_ArrayForEach( it, page ) {

      if ( 0 == strcmp( str( it, "id" ), t_id ) ) {

        cJSON * item = cJSON_Duplicate( it, true );
        cJSON_Delete( page );
        return item;
      }
    }
    cJSON_Delete( page );
    if ( 0 == n ) {

      return NULL;
    }
    from += (unsigned)n;
  }
}

// Frees an upload slot a refused command left (nothing if it is gone already).
static void dropQuiet( unsigned t_x ) { cJSON_Delete( linkEnvRequest( USB, req( "{'cmd':'xfer.drop','x':%u}", t_x, 0 ) ) ); }

static bool fileThere( const char * t_dir, const char * t_id, const char * t_ext ) {

  size_t n = 0;
  return ERR_OK == storageSizeBin( t_dir, t_id, t_ext, &n );
}

// ---------------------------------------------------------------- hello

static void test_hello_caps_limits_code( void ) {

  cJSON *       r      = linkEnvOk( USB, "{'cmd':'hello'}" );
  const cJSON * limits = jsonGet( r, "limits" );
  TEST_ASSERT_EQUAL_INT( 196608, (int)jsonNum( limits, "xfer", 0 ) );
  TEST_ASSERT_EQUAL_INT( 196608, (int)jsonNum( limits, "wasm_bytes", 0 ) );
  TEST_ASSERT_EQUAL_INT( 4, (int)jsonNum( limits, "code_packages", 0 ) );
  TEST_ASSERT_EQUAL_INT( 6, (int)jsonNum( limits, "code_nodes", 0 ) );
  bool          caps = false;
  const cJSON * it;
  cJSON_ArrayForEach( it, jsonGet( r, "caps" ) ) {

    caps = caps || 0 == strcmp( it->valuestring, "code" );
  }
  TEST_ASSERT_EQUAL( vmAvailable(), caps );
  const cJSON * code = jsonGet( r, "code" );
  if ( vmAvailable() ) {

    static const char * const kFns[]  = { "drv_detect", "drv_init", "drv_poll", "drv_write", "drv_stop", "drv_safe" };
    static const int          kWant[] = { 2000000, 150, 20000000, 2000, 2000000, 150, 2000000, 150, 500000, 100, 500000, 100 };
    TEST_ASSERT_EQUAL_INT( 1, (int)jsonNum( code, "abi", 0 ) );
    for ( int k = 0; k < 6; ++k ) {

      const cJSON * b = jsonGet( jsonGet( code, "budgets" ), kFns[k] );
      TEST_ASSERT_EQUAL_INT_MESSAGE( 2, cJSON_GetArraySize( b ), kFns[k] );
      TEST_ASSERT_EQUAL_INT_MESSAGE( kWant[2 * k], (int)cJSON_GetArrayItem( b, 0 )->valuedouble, kFns[k] );
      TEST_ASSERT_EQUAL_INT_MESSAGE( kWant[2 * k + 1], (int)cJSON_GetArrayItem( b, 1 )->valuedouble, kFns[k] );
    }
  }
  else {

    TEST_ASSERT_NULL( code );  // present with "code" only
  }
  cJSON_Delete( r );
}

// ---------------------------------------------------------------- xfer.put have

static cJSON * put( size_t t_len, uint32_t t_crc, const char * t_sha ) {

  char json[200];
  snprintf( json, sizeof json, "{'cmd':'xfer.put','size':%u,'crc':'%08x'%s%s%s}", (unsigned)t_len, (unsigned)t_crc,
            t_sha ? ",'sha256':'" : "", t_sha ? t_sha : "", t_sha ? "'" : "" );
  return linkEnvOk( USB, json );
}

static void test_put_have_from_ram_cache( void ) {

  char     sha[kSha256Hex + 1];
  uint32_t crc = codecCrc32( 0, s_wasm, s_wasmLen );
  codecSha256Hex( s_wasm, s_wasmLen, sha );
  cJSON * r = put( s_wasmLen, crc, sha );
  TEST_ASSERT_FALSE( cJSON_IsTrue( jsonGet( r, "have" ) ) );  // nothing consumed yet
  cJSON_Delete( linkEnvOk( USB, req( "{'cmd':'xfer.drop','x':%u}", (unsigned)jsonNum( r, "x", 0 ), 0 ) ) );
  cJSON_Delete( r );
  cJSON_Delete( linkEnvOk( USB, req( "{'cmd':'drv.check','x':%u,'wasm':%u}", upManifest(), upWasm() ) ) );
  r = put( s_wasmLen, crc, sha );
  TEST_ASSERT_TRUE( cJSON_IsTrue( jsonGet( r, "have" ) ) );  // the module drv.check consumed
  unsigned x = (unsigned)jsonNum( r, "x", 0 );
  cJSON_Delete( r );
  r = linkEnvOk( USB, req( "{'cmd':'drv.test','x':%u,'wasm':%u}", upManifest(), x ) );  // usable without xfer.data
  TEST_ASSERT_EQUAL_STRING( backendHere(), str( jsonGet( r, "code" ), "backend" ) );
  cJSON_Delete( r );
  r = put( s_wasmLen, crc ^ 1u, sha );  // size, CRC and hash must all match
  TEST_ASSERT_FALSE( cJSON_IsTrue( jsonGet( r, "have" ) ) );
  cJSON_Delete( r );
  r = put( s_wasmLen, crc, NULL );
  TEST_ASSERT_FALSE( cJSON_IsTrue( jsonGet( r, "have" ) ) );
  cJSON_Delete( r );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'xfer.put','size':10,'crc':'00000001','sha256':'ABC'}" ) );
  TEST_ASSERT_NOT_NULL( strstr( linkEnvLastMsg(), "sha256" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'xfer.put','size':196609,'crc':'00000001'}" ) );
}

// From an installed /drv/<id>.wasm (the RAM cache is empty after a reboot): only modules that run in the VM.
static void test_put_have_from_installed_file( void ) {

  if ( !testCodeReady( "sim/tests/packages/t_sum/t_sum.wasm" ) ) {

    return;
  }
  install();
  reboot();
  char sha[kSha256Hex + 1];
  codecSha256Hex( s_wasm, s_wasmLen, sha );
  cJSON * r = put( s_wasmLen, codecCrc32( 0, s_wasm, s_wasmLen ), sha );
  TEST_ASSERT_TRUE( cJSON_IsTrue( jsonGet( r, "have" ) ) );
  cJSON_Delete( r );
}

// ---------------------------------------------------------------- drv.check, drv.test

static void test_check( void ) {

  cJSON * r = linkEnvOk( USB, req( "{'cmd':'drv.check','x':%u,'wasm':%u}", upManifest(), upWasm() ) );
  TEST_ASSERT_TRUE( cJSON_IsTrue( jsonGet( r, "ok" ) ) );
  TEST_ASSERT_EQUAL_INT( 0, cJSON_GetArraySize( jsonGet( r, "problems" ) ) );
  const cJSON * test = cJSON_GetArrayItem( jsonGet( r, "tests" ), 0 );
  TEST_ASSERT_TRUE( cJSON_IsTrue( jsonGet( test, "pass" ) ) );
  const cJSON * code = jsonGet( r, "code" );
  char          sha[kSha256Hex + 1];
  codecSha256Hex( s_wasm, s_wasmLen, sha );
  TEST_ASSERT_EQUAL_INT( (int)s_wasmLen, (int)jsonNum( code, "bytes", 0 ) );
  TEST_ASSERT_EQUAL_STRING( sha, str( code, "sha256" ) );
  const cJSON * exports = jsonGet( code, "exports" );
  TEST_ASSERT_EQUAL_INT( 2, cJSON_GetArraySize( exports ) );
  TEST_ASSERT_EQUAL_STRING( "drv_init", cJSON_GetArrayItem( exports, 0 )->valuestring );
  TEST_ASSERT_EQUAL_STRING( "drv_poll", cJSON_GetArrayItem( exports, 1 )->valuestring );
  const cJSON * poll = jsonGet( jsonGet( code, "use" ), "drv_poll" );
  TEST_ASSERT_NOT_NULL( jsonGet( poll, "insns" ) );
  TEST_ASSERT_NOT_NULL( jsonGet( poll, "host_ms" ) );
  cJSON_Delete( r );
}

static void test_test_logic( void ) {

  cJSON * r = linkEnvOk( USB, req( "{'cmd':'drv.test','x':%u,'wasm':%u,'inputs':{'a':1,'b':2},'trace':true}",
                                   upManifest(), upWasm() ) );
  TEST_ASSERT_EQUAL_INT( 0, cJSON_GetArraySize( jsonGet( r, "trace" ) ) );  // logic has no bus; no addr needed
  const cJSON * polls = jsonGet( r, "polls" );
  TEST_ASSERT_TRUE( cJSON_GetArraySize( polls ) >= 1 );
  TEST_ASSERT_EQUAL_INT( 3, (int)jsonNum( jsonGet( cJSON_GetArrayItem( polls, 0 ), "outputs" ), "sum", 0 ) );
  const cJSON * code = jsonGet( r, "code" );
  TEST_ASSERT_EQUAL_STRING( backendHere(), str( code, "backend" ) );
  TEST_ASSERT_NOT_NULL( jsonGet( jsonGet( code, "use" ), "drv_init" ) );
  TEST_ASSERT_EQUAL_INT( 0, cJSON_GetArraySize( jsonGet( code, "log" ) ) );
  TEST_ASSERT_EQUAL_INT( 0, (int)jsonNum( code, "log_dropped", -1 ) );
  cJSON_Delete( r );
}

// ---------------------------------------------------------------- errors of §2.8

static void expectErr( const char * t_req, const char * t_code, const char * t_part ) {

  TEST_ASSERT_EQUAL_STRING_MESSAGE( t_code, linkEnvErr( USB, t_req ), linkEnvLastMsg() );
  TEST_ASSERT_NOT_NULL_MESSAGE( strstr( linkEnvLastMsg(), t_part ), linkEnvLastMsg() );
}

static void test_wasm_argument_errors( void ) {

  static const char * const kCmds[] = { "drv.check", "drv.test", "drv.install" };
  for ( int k = 0; k < 3; ++k ) {

    char json[160];
    snprintf( json, sizeof json, "{'cmd':'%s','x':%u}", kCmds[k], upManifest() );
    expectErr( json, "bad_args", "\"wasm\"" );  // required with a code manifest
    size_t   len;
    char *   decl = testReadFile( "drivers/sht40.json", &len );
    unsigned w    = upWasm();
    snprintf( json, sizeof json, "{'cmd':'%s','x':%u,'wasm':%u,'addr':68}", kCmds[k], up( decl, len ), w );
    expectErr( json, "bad_args", "declarative" );  // refused with a declarative one
    dropQuiet( w );
    memFree( decl );
  }
}

// A module upload the command never took (its manifest failed first) is dropped: three refused commands in a row
// would otherwise fill both upload slots, and a used handle is gone ("expired").
static void test_unused_module_upload_is_dropped( void ) {

  static const char         kBroken[] = "{\"id\":\"t_sum\",";
  static const char * const kCmds[]   = { "drv.check", "drv.test", "drv.install" };
  for ( int k = 0; k < 3; ++k ) {

    char     json[160];
    unsigned w = upWasm();
    snprintf( json, sizeof json, "{'cmd':'%s','x':%u,'wasm':%u}", kCmds[k], up( kBroken, sizeof kBroken - 1 ), w );
    cJSON_Delete( linkEnvRequest( USB, json ) );
    expectErr( req( "{'cmd':'xfer.drop','x':%u}", w, 0 ), "expired", "" );
  }
}

static void test_hash_mismatch_is_invalid_driver( void ) {

  static const uint8_t kOther[] = { 0x00, 0x61, 0x73, 0x6D, 0x01, 0x00, 0x00, 0x00, 0x42 };
  expectErr( req( "{'cmd':'drv.check','x':%u,'wasm':%u}", upManifest(), up( kOther, sizeof kOther ) ), "invalid_driver",
             "/code/wasm_sha256" );
  cJSON * res = linkEnvRequest( USB, req( "{'cmd':'drv.install','x':%u,'wasm':%u}", upManifest(), up( kOther, sizeof kOther ) ) );
  TEST_ASSERT_FALSE( cJSON_IsTrue( jsonGet( res, "ok" ) ) );
  char * text = cJSON_PrintUnformatted( res );
  TEST_ASSERT_NOT_NULL_MESSAGE( strstr( text, "/code/wasm_sha256" ), text );  // problems with paths
  cJSON_free( text );
  cJSON_Delete( res );
  TEST_ASSERT_FALSE( fileThere( kStorageDrvDir, "t_sum", ".wasm" ) );
}

// With the VM, a module it refuses is invalid_driver at /code; without it, a package that is not compiled in is
// unsupported.
static void test_refused_module_or_unsupported( void ) {

  if ( vmAvailable() ) {

    size_t          len;
    const uint8_t * stand = codeEnvModule( "t_trap", &len );  // the right hash, but no real module
    const char *    text  = codeEnvManifest( "t_trap" );
    expectErr( req( "{'cmd':'drv.check','x':%u,'wasm':%u}", up( text, strlen( text ) ), up( stand, len ) ),
               "invalid_driver", "/code" );
    return;
  }
  char * other = memAlloc( s_manifestLen + 8, MEM_BIG );
  char * at    = strstr( s_manifest, "\"t_sum\"" );
  size_t head  = (size_t)( at - s_manifest );
  memcpy( other, s_manifest, head );
  memcpy( other + head, "\"t_nowhere\"", 11 );
  memcpy( other + head + 11, at + 7, s_manifestLen - head - 7 );
  size_t len = s_manifestLen + 4;
  expectErr( req( "{'cmd':'drv.check','x':%u,'wasm':%u}", up( other, len ), upWasm() ), "unsupported", "no VM" );
  expectErr( req( "{'cmd':'drv.install','x':%u,'wasm':%u}", up( other, len ), upWasm() ), "unsupported", "no VM" );
  memFree( other );
}

static void test_manifest_cap_too_large( void ) {

  size_t len = kMaxDriverBytes + 100;
  char * big = memAlloc( len, MEM_BIG );
  memcpy( big, s_manifest, s_manifestLen );
  memset( big + s_manifestLen - 1, ' ', len - s_manifestLen );
  big[len - 1] = '}';
  expectErr( req( "{'cmd':'drv.check','x':%u,'wasm':%u}", up( big, len ), upWasm() ), "too_large", "16384" );
  memFree( big );
}

static void test_install_storage_error( void ) {

  size_t   fill = 4 * 1024 * 1024 - 6000;
  uint8_t * buf = calloc( 1, fill );
  TEST_ASSERT_EQUAL( ERR_OK, storageWriteBin( "/sys", "filler", ".bin", buf, fill ) );
  free( buf );
  expectErr( req( "{'cmd':'drv.install','x':%u,'wasm':%u}", upManifest(), upWasm() ), "storage", "Not enough storage" );
  TEST_ASSERT_FALSE( fileThere( kStorageDrvDir, "t_sum", ".wasm" ) );
  TEST_ASSERT_EQUAL( ERR_OK, storageRemoveBin( "/sys", "filler", ".bin" ) );
  install();
}

// ---------------------------------------------------------------- install, list, read, remove

static void test_install_list_read_remove( void ) {

  install();
  TEST_ASSERT_TRUE( fileThere( kStorageDrvDir, "t_sum", ".wasm" ) );
  TEST_ASSERT_TRUE( fileThere( kStorageDrvDir, "t_sum", ".json" ) );
  expectErr( req( "{'cmd':'drv.install','x':%u,'wasm':%u}", upManifest(), upWasm() ), "exists", "force" );
  cJSON * item = listed( "t_sum" );
  TEST_ASSERT_NOT_NULL( item );
  TEST_ASSERT_EQUAL_STRING( "installed", str( item, "source" ) );
  TEST_ASSERT_EQUAL_STRING( backendHere(), str( item, "code" ) );
  TEST_ASSERT_EQUAL_INT( vmAvailable() ? (int)s_wasmLen : 0, (int)jsonNum( item, "bytes", 0 ) );
  cJSON_Delete( item );
  item = listed( "sht40" );
  TEST_ASSERT_NOT_NULL( item );
  TEST_ASSERT_NULL( jsonGet( item, "code" ) );  // declarative drivers have none
  cJSON_Delete( item );

  cJSON * r   = linkEnvOk( USB, "{'cmd':'drv.read','id':'t_sum','part':'manifest'}" );
  char *  doc = linkEnvDownload( USB, r );
  TEST_ASSERT_NOT_NULL( strstr( doc, "wasm_sha256" ) );
  free( doc );
  cJSON_Delete( r );
  if ( vmAvailable() ) {

    r = linkEnvOk( USB, "{'cmd':'drv.read','id':'t_sum','part':'wasm'}" );
    TEST_ASSERT_EQUAL_INT( (int)s_wasmLen, (int)jsonNum( r, "size", 0 ) );
    char sha[kSha256Hex + 1];
    codecSha256Hex( s_wasm, s_wasmLen, sha );
    TEST_ASSERT_EQUAL_STRING( sha, str( r, "sha256" ) );
    doc = linkEnvDownload( USB, r );
    TEST_ASSERT_EQUAL_MEMORY( s_wasm, doc, s_wasmLen );
    free( doc );
    cJSON_Delete( r );
  }
  else {

    expectErr( "{'cmd':'drv.read','id':'t_sum','part':'wasm'}", "not_found", "has no module" );  // native here
  }
  expectErr( "{'cmd':'drv.read','id':'sht40','part':'wasm'}", "not_found", "has no module" );
  expectErr( "{'cmd':'drv.read','id':'t_sum','part':'source'}", "bad_args", "part" );

  reboot();  // installed packages come back from /drv
  item = listed( "t_sum" );
  TEST_ASSERT_EQUAL_STRING( backendHere(), str( item, "code" ) );
  cJSON_Delete( item );

  const char * kv = "{\"last\":\"AQAAAA==\"}";
  TEST_ASSERT_EQUAL( ERR_OK, storageWrite( kStorageKvDir, "t_sum", kv, strlen( kv ) ) );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'drv.remove','id':'t_sum'}" ) );
  TEST_ASSERT_FALSE( fileThere( kStorageDrvDir, "t_sum", ".wasm" ) );
  TEST_ASSERT_FALSE( fileThere( kStorageDrvDir, "t_sum", ".json" ) );
  TEST_ASSERT_FALSE( fileThere( kStorageKvDir, "t_sum", ".json" ) );
  TEST_ASSERT_NULL( listed( "t_sum" ) );
}

// ---------------------------------------------------------------- descriptor, graph.status

static void test_descriptor_and_graph_status( void ) {

  install();
  cJSON *       r   = linkEnvOk( USB, "{'cmd':'catalog.get'}" );
  char *        doc = linkEnvDownload( USB, r );
  cJSON *       cat = cJSON_Parse( doc );
  const cJSON * it, *desc = NULL;
  cJSON_ArrayForEach( it, cat ) {

    desc = 0 == strcmp( str( it, "type" ), "drv:t_sum" ) ? it : desc;
  }
  TEST_ASSERT_NOT_NULL( desc );
  TEST_ASSERT_EQUAL_STRING( "custom", str( desc, "category" ) );
  const cJSON * drv  = jsonGet( desc, "driver" );
  const cJSON * code = jsonGet( drv, "code" );
  TEST_ASSERT_EQUAL_STRING( "logic", str( drv, "kind" ) );
  TEST_ASSERT_EQUAL_INT( 1, (int)jsonNum( code, "abi", 0 ) );
  TEST_ASSERT_EQUAL_STRING( backendHere(), str( code, "backend" ) );
  TEST_ASSERT_EQUAL_INT( vmAvailable() ? (int)s_wasmLen : 0, (int)jsonNum( code, "bytes", -1 ) );
  TEST_ASSERT_EQUAL_INT( 20, (int)jsonNum( code, "period_ms", 0 ) );
  TEST_ASSERT_NOT_NULL( jsonGet( code, "sha256" ) );
  cJSON_Delete( cat );
  free( doc );
  cJSON_Delete( r );

  harnessLoad( "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'s','type':'drv:t_sum'}],'links':[]}" );
  harnessRun( 300 );
  r = linkEnvOk( USB, "{'cmd':'graph.status'}" );
  const cJSON * node = cJSON_GetArrayItem( jsonGet( r, "nodes" ), 0 );
  TEST_ASSERT_EQUAL_STRING( "s", str( node, "id" ) );
  TEST_ASSERT_EQUAL_STRING( "ok", str( node, "state" ) );
  code = jsonGet( node, "code" );
  TEST_ASSERT_NOT_NULL( code );
  TEST_ASSERT_EQUAL_STRING( backendHere(), str( code, "backend" ) );
  TEST_ASSERT_NOT_NULL( jsonGet( code, "insns" ) );
  TEST_ASSERT_NOT_NULL( jsonGet( code, "host_ms" ) );
  cJSON_Delete( r );
  expectErr( "{'cmd':'drv.remove','id':'t_sum'}", "in_use", "" );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_hello_caps_limits_code );
  RUN_TEST( test_put_have_from_ram_cache );
  RUN_TEST( test_put_have_from_installed_file );
  RUN_TEST( test_check );
  RUN_TEST( test_test_logic );
  RUN_TEST( test_wasm_argument_errors );
  RUN_TEST( test_unused_module_upload_is_dropped );
  RUN_TEST( test_hash_mismatch_is_invalid_driver );
  RUN_TEST( test_refused_module_or_unsupported );
  RUN_TEST( test_manifest_cap_too_large );
  RUN_TEST( test_install_storage_error );
  RUN_TEST( test_install_list_read_remove );
  RUN_TEST( test_descriptor_and_graph_status );
  return UNITY_END();
}
