// test_proto_drv.c – The I2C and driver commands of the link protocol (PLAN §6.3) and the simulator's sim.* commands,
// on the simulated device with replayed Qwiic devices: scan, raw transfers and their refusals, drv.check, drv.test,
// install / remove with storage and catalog events, and installed drivers across a reboot. M23: "wasm" is refused
// for declarative drivers, manifests are capped at 16384 bytes, and declarative items in drv.list carry no "code".
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/mem.h"
#include "caznic/limits.h"
#include "link_env.h"
#include "plant.h"
#include "sim_harness.h"
#include "test_env.h"
#include "unity.h"

#define USB LINK_USB

void setUp( void ) {

  harnessSetUp();
  linkEnvOpen( USB );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'hello','control':true}" ) );
}

void tearDown( void ) {

  TEST_ASSERT_LESS_THAN_UINT32( kLineMax, linkEnvLongest( USB ) );
  harnessTearDown();
}

static const char * str( const cJSON * t_obj, const char * t_key ) { return cJSON_GetStringValue( cJSON_GetObjectItem( t_obj, t_key ) ); }

static bool hasString( const cJSON * t_array, const char * t_s ) {

  const cJSON * it;
  cJSON_ArrayForEach( it, t_array ) {

    if ( cJSON_IsString( it ) && 0 == strcmp( it->valuestring, t_s ) ) {

      return true;
    }
  }
  return false;
}

static unsigned uploadFile( const char * t_relPath ) {

  size_t   len;
  char *   text = testReadFile( t_relPath, &len );
  unsigned x    = linkEnvUpload( USB, text, len );
  memFree( text );
  return x;
}

static unsigned uploadText( const char * t_text ) { return linkEnvUpload( USB, t_text, strlen( t_text ) ); }

// The sht40 file with another version; s_bundled is the version of the file itself.
static char s_bundled[16];

static char * sht40As( const char * t_version ) { return testDriverAs( "drivers/sht40.json", t_version, s_bundled, NULL ); }

// A reset after a long uptime (the boot-loop guard would count quick ones).
static void reboot( void ) {

  halHostBoard()->bootCounter = 0;
  simDeviceReboot();
  linkEnvOpen( USB );
}

static void addSht40( void ) { cJSON_Delete( linkEnvOk( USB, "{'cmd':'sim.device.add','driver':'sht40','addr':'0x44'}" ) ); }

// ---------------------------------------------------------------- I2C

static void test_scan( void ) {

  addSht40();
  cJSON *       r     = linkEnvOk( USB, "{'cmd':'i2c.scan'}" );
  const cJSON * found = cJSON_GetObjectItem( r, "found" );
  TEST_ASSERT_TRUE( cJSON_IsTrue( cJSON_GetObjectItem( cJSON_GetObjectItem( r, "bus" ), "sda" ) ) );
  TEST_ASSERT_EQUAL( 2, cJSON_GetArraySize( found ) );
  const cJSON * sht = cJSON_GetArrayItem( found, 0 );
  const cJSON * ina = cJSON_GetArrayItem( found, 1 );
  TEST_ASSERT_EQUAL_STRING( "0x44", str( sht, "addr" ) );
  TEST_ASSERT_TRUE( cJSON_IsNull( cJSON_GetObjectItem( sht, "mux_ch" ) ) );
  TEST_ASSERT_TRUE( cJSON_IsNull( cJSON_GetObjectItem( sht, "used_by" ) ) );
  TEST_ASSERT_TRUE( hasString( cJSON_GetObjectItem( sht, "matches" ), "sht40" ) );
  TEST_ASSERT_EQUAL_STRING( "system", str( ina, "used_by" ) );
  cJSON_Delete( r );
  r = linkEnvOk( USB, "{'cmd':'i2c.scan','detect':true}" );  // the replay answers from the vector's detect lines
  TEST_ASSERT_TRUE( hasString( cJSON_GetObjectItem( cJSON_GetArrayItem( cJSON_GetObjectItem( r, "found" ), 0 ), "matches" ), "sht40" ) );
  cJSON_Delete( r );
  // the scan left the replay's init and poll script where it was: the node starts and reads 25 °C
  harnessLoad( "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'air','type':'drv:sht40'}],'links':[]}" );
  harnessRun( 300 );
  TEST_ASSERT_EQUAL_INT( NODE_OK, harnessNodeState( "air" ) );
}

static void test_scan_finds_a_multiplexer( void ) {

  cJSON_Delete( linkEnvOk( USB, "{'cmd':'sim.device.add','driver':'sht40','addr':'0x44','mux_ch':2}" ) );
  cJSON *       r     = linkEnvOk( USB, "{'cmd':'i2c.scan'}" );
  const cJSON * mux   = cJSON_GetObjectItem( r, "mux" );
  const cJSON * found = cJSON_GetObjectItem( r, "found" );
  TEST_ASSERT_EQUAL_STRING( "0x70", str( mux, "addr" ) );
  TEST_ASSERT_TRUE( cJSON_IsFalse( cJSON_GetObjectItem( mux, "configured" ) ) );  // the configuration has none
  const cJSON * sht = cJSON_GetArrayItem( found, cJSON_GetArraySize( found ) - 1 );
  TEST_ASSERT_EQUAL_STRING( "0x44", str( sht, "addr" ) );
  TEST_ASSERT_EQUAL_INT( 2, cJSON_GetObjectItem( sht, "mux_ch" )->valueint );
  TEST_ASSERT_TRUE( hasString( cJSON_GetObjectItem( sht, "matches" ), "sht40" ) );
  cJSON_Delete( r );
  // the last device behind a channel takes the simulated multiplexer with it
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'sim.device.remove','addr':'0x44','mux_ch':2}" ) );
  r = linkEnvOk( USB, "{'cmd':'i2c.scan'}" );
  TEST_ASSERT_TRUE( cJSON_IsNull( cJSON_GetObjectItem( r, "mux" ) ) );
  TEST_ASSERT_EQUAL( 1, cJSON_GetArraySize( cJSON_GetObjectItem( r, "found" ) ) );  // the INA237
  cJSON_Delete( r );
}

// A native Qwiic type (the RGB matrix) is matched like a driver file: by its descriptor's addresses, confirmed by its
// detect hook. The NeoSlider shares the matrix's address range: neither is offered for the other's chip.
static const cJSON * foundAt( const cJSON * t_scan, const char * t_addr ) {

  const cJSON * e = NULL;
  cJSON_ArrayForEach( e, cJSON_GetObjectItem( t_scan, "found" ) ) {

    if ( 0 == strcmp( t_addr, str( e, "addr" ) ) ) {

      return e;
    }
  }
  return NULL;
}

static void test_scan_matches_the_native_matrix( void ) {

  cJSON_Delete( linkEnvOk( USB, "{'cmd':'sim.device.add','driver':'is31fl3741','addr':'0x30'}" ) );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'sim.device.add','driver':'seesaw_neoslider','addr':'0x31'}" ) );
  cJSON *       r      = linkEnvOk( USB, "{'cmd':'i2c.scan','detect':true}" );
  const cJSON * matrix = cJSON_GetObjectItem( foundAt( r, "0x30" ), "matches" );
  const cJSON * slider = cJSON_GetObjectItem( foundAt( r, "0x31" ), "matches" );
  TEST_ASSERT_TRUE( hasString( matrix, "is31fl3741" ) );
  TEST_ASSERT_FALSE( hasString( matrix, "seesaw_neoslider" ) );
  TEST_ASSERT_TRUE( hasString( slider, "seesaw_neoslider" ) );
  TEST_ASSERT_FALSE( hasString( slider, "is31fl3741" ) );
  cJSON_Delete( r );
  // the modelled chip runs the node
  harnessLoad( "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'m','type':'is31fl3741'}],'links':[]}" );
  harnessRun( 300 );
  TEST_ASSERT_EQUAL_INT( NODE_OK, harnessNodeState( "m" ) );
}

static void test_xfer_and_refusals( void ) {

  addSht40();
  cJSON * r = linkEnvOk( USB, "{'cmd':'i2c.xfer','addr':68,'w':'FD','r':6}" );
  TEST_ASSERT_EQUAL_STRING( "66 66 93 72 B0 DC", str( r, "r" ) );
  cJSON_Delete( r );
  TEST_ASSERT_EQUAL_STRING( "refused", linkEnvErr( USB, "{'cmd':'i2c.xfer','addr':'0x45','w':'00 00'}" ) );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'i2c.xfer','addr':'0x45','r':2}" ) );  // reading the INA237 is harmless
  cJSON * res = linkEnvRequest( USB, "{'cmd':'i2c.xfer','addr':'0x50','r':1}" );
  cJSON * err = cJSON_GetObjectItem( res, "err" );
  TEST_ASSERT_EQUAL_STRING( "i2c", str( err, "code" ) );
  TEST_ASSERT_EQUAL_STRING( "nack", str( cJSON_GetObjectItem( err, "details" ), "code" ) );
  TEST_ASSERT_EQUAL_STRING( "0x50", str( cJSON_GetObjectItem( err, "details" ), "addr" ) );
  cJSON_Delete( res );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'i2c.xfer','addr':'0x50','w':'XY'}" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'i2c.xfer','addr':'0x50','mux_ch':1,'r':1}" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'i2c.xfer','addr':200,'r':1}" ) );
  harnessLoad( "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'air','type':'drv:sht40'}],'links':[]}" );
  TEST_ASSERT_EQUAL_STRING( "in_use", linkEnvErr( USB, "{'cmd':'i2c.xfer','addr':'0x44','r':1}" ) );
  r = linkEnvOk( USB, "{'cmd':'i2c.scan'}" );
  TEST_ASSERT_EQUAL_STRING( "air", str( cJSON_GetArrayItem( cJSON_GetObjectItem( r, "found" ), 0 ), "used_by" ) );
  cJSON_Delete( r );
  r = linkEnvOk( USB, "{'cmd':'i2c.recover'}" );
  TEST_ASSERT_TRUE( cJSON_IsTrue( cJSON_GetObjectItem( r, "scl" ) ) );
  cJSON_Delete( r );
}

// ---------------------------------------------------------------- drivers

static void test_list_and_read( void ) {

  cJSON * r = linkEnvOk( USB, "{'cmd':'drv.list'}" );
  TEST_ASSERT_TRUE( cJSON_IsArray( r ) );
  TEST_ASSERT_TRUE( cJSON_GetArraySize( r ) >= 10 );
  TEST_ASSERT_EQUAL_STRING( "bundled", str( cJSON_GetArrayItem( r, 0 ), "source" ) );
  cJSON_Delete( r );
  r          = linkEnvOk( USB, "{'cmd':'drv.read','id':'sht40'}" );
  char * doc = linkEnvDownload( USB, r );
  size_t len;
  char * file = testReadFile( "drivers/sht40.json", &len );
  TEST_ASSERT_EQUAL_STRING( file, doc );
  memFree( file );
  free( doc );
  cJSON_Delete( r );
  TEST_ASSERT_EQUAL_STRING( "not_found", linkEnvErr( USB, "{'cmd':'drv.read','id':'nope'}" ) );
}

static void test_check( void ) {

  char    req[96];
  snprintf( req, sizeof req, "{'cmd':'drv.check','x':%u}", uploadFile( "drivers/sht40.json" ) );
  cJSON * r = linkEnvOk( USB, req );
  TEST_ASSERT_TRUE( cJSON_IsTrue( cJSON_GetObjectItem( r, "ok" ) ) );
  TEST_ASSERT_TRUE( cJSON_IsTrue( cJSON_GetObjectItem( cJSON_GetArrayItem( cJSON_GetObjectItem( r, "tests" ), 0 ), "pass" ) ) );
  cJSON_Delete( r );
  snprintf( req, sizeof req, "{'cmd':'drv.check','x':%u}", uploadText( "{\"caznic_driver\":1,\"id\":\"x\"}" ) );
  r = linkEnvOk( USB, req );
  TEST_ASSERT_TRUE( cJSON_IsFalse( cJSON_GetObjectItem( r, "ok" ) ) );
  TEST_ASSERT_TRUE( cJSON_GetArraySize( cJSON_GetObjectItem( r, "problems" ) ) > 0 );
  TEST_ASSERT_NOT_NULL( str( cJSON_GetArrayItem( cJSON_GetObjectItem( r, "problems" ), 0 ), "path" ) );
  cJSON_Delete( r );
  snprintf( req, sizeof req, "{'cmd':'drv.check','x':%u}", uploadText( "not json" ) );
  r = linkEnvOk( USB, req );
  TEST_ASSERT_TRUE( cJSON_IsFalse( cJSON_GetObjectItem( r, "ok" ) ) );
  cJSON_Delete( r );
}

static void test_test_run( void ) {

  addSht40();
  cJSON * r = linkEnvOk( USB, "{'cmd':'drv.test','id':'sht40','addr':'0x44','polls':2,'trace':true}" );
  TEST_ASSERT_TRUE( cJSON_IsTrue( cJSON_GetObjectItem( cJSON_GetObjectItem( r, "init" ), "ok" ) ) );
  cJSON * polls = cJSON_GetObjectItem( r, "polls" );
  TEST_ASSERT_EQUAL( 2, cJSON_GetArraySize( polls ) );
  cJSON * out = cJSON_GetObjectItem( cJSON_GetArrayItem( polls, 1 ), "outputs" );
  TEST_ASSERT_NUM( 25.0, cJSON_GetNumberValue( cJSON_GetObjectItem( out, "temperature" ) ), 0.01 );
  cJSON * trace = cJSON_GetObjectItem( r, "trace" );
  bool    sawInit = false, sawPoll = false;
  const cJSON * t;
  cJSON_ArrayForEach( t, trace ) {

    sawInit = sawInit || ( 0 == strcmp( str( t, "phase" ), "init" ) && 0 == strcmp( str( t, "w" ), "94" ) );
    sawPoll = sawPoll || ( 0 == strcmp( str( t, "phase" ), "poll" ) && str( t, "r" ) && 0 == strcmp( str( t, "r" ), "66 66 93 72 B0 DC" ) );
  }
  TEST_ASSERT_TRUE( sawInit );
  TEST_ASSERT_TRUE( sawPoll );
  cJSON_Delete( r );
  TEST_ASSERT_EQUAL_STRING( "refused", linkEnvErr( USB, "{'cmd':'drv.test','id':'sht40','addr':'0x45'}" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'drv.test','id':'sht40','addr':'0x44','params':[1]}" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'drv.test','id':'sht40','addr':'0x44','polls':50}" ) );
  r = linkEnvOk( USB, "{'cmd':'drv.test','id':'sht40','addr':'0x40','polls':1}" );  // nobody there: a result, not an error
  TEST_ASSERT_TRUE( cJSON_IsFalse( cJSON_GetObjectItem( cJSON_GetObjectItem( r, "init" ), "ok" ) ) );
  TEST_ASSERT_EQUAL_STRING( "nack", str( cJSON_GetObjectItem( cJSON_GetObjectItem( r, "init" ), "err" ), "code" ) );
  cJSON_Delete( r );
}

// An actuator runs only while safety lets it, an uploaded one only once its vectors pass, and it ends with its safe
// bytes (traced as phase "safe").
static void test_test_actuator( void ) {

  cJSON * r     = linkEnvOk( USB, "{'cmd':'drv.test','id':'pca9685_servo','addr':'0x40','polls':1,'trace':true}" );
  cJSON * trace = cJSON_GetObjectItem( r, "trace" );
  cJSON * last  = cJSON_GetArrayItem( trace, cJSON_GetArraySize( trace ) - 1 );
  TEST_ASSERT_EQUAL_STRING( "safe", str( last, "phase" ) );
  TEST_ASSERT_EQUAL_STRING( "FD 10", str( last, "w" ) );
  cJSON_Delete( r );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'safety.stop'}" ) );
  TEST_ASSERT_EQUAL_STRING( "refused", linkEnvErr( USB, "{'cmd':'drv.test','id':'pca9685_servo','addr':'0x40'}" ) );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'safety.reset'}" ) );
  size_t len;
  char * text = testReadFile( "drivers/pca9685_servo.json", &len );
  for ( char * at = strstr( text, "\"w FD 10\"" ); at; at = strstr( at, "\"w FD 10\"" ) ) {

    memcpy( at, "\"w FD 00\"", 9 );  // a safe transcript the safe bytes do not match
  }
  char req[96];
  snprintf( req, sizeof req, "{'cmd':'drv.test','x':%u,'addr':64}", linkEnvUpload( USB, text, len ) );
  TEST_ASSERT_EQUAL_STRING( "invalid_driver", linkEnvErr( USB, req ) );
  memFree( text );
}

static void test_test_from_upload( void ) {

  char req[128];
  addSht40();
  snprintf( req, sizeof req, "{'cmd':'drv.test','x':%u,'addr':68}", uploadFile( "drivers/sht40.json" ) );
  cJSON * r = linkEnvOk( USB, req );
  TEST_ASSERT_EQUAL( 3, cJSON_GetArraySize( cJSON_GetObjectItem( r, "polls" ) ) );
  TEST_ASSERT_EQUAL( 0, cJSON_GetArraySize( cJSON_GetObjectItem( r, "trace" ) ) );  // trace not asked for
  cJSON_Delete( r );
  snprintf( req, sizeof req, "{'cmd':'drv.test','x':%u,'addr':68}", uploadText( "{}" ) );
  TEST_ASSERT_EQUAL_STRING( "invalid_driver", linkEnvErr( USB, req ) );
}

static void test_declarative_with_wasm_and_manifest_cap( void ) {

  static const char * const kCmds[] = { "drv.check", "drv.test", "drv.install" };
  char                      req[160];
  for ( int k = 0; k < 3; ++k ) {

    unsigned w = uploadText( "module" );
    snprintf( req, sizeof req, "{'cmd':'%s','x':%u,'wasm':%u,'addr':68}", kCmds[k], uploadFile( "drivers/sht40.json" ), w );
    TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, req ) );
    TEST_ASSERT_NOT_NULL_MESSAGE( strstr( linkEnvLastMsg(), "declarative" ), linkEnvLastMsg() );
    snprintf( req, sizeof req, "{'cmd':'xfer.drop','x':%u}", w );
    cJSON_Delete( linkEnvRequest( USB, req ) );
  }
  size_t len;
  char * text = testReadFile( "drivers/sht40.json", &len );
  char * big  = memAlloc( kMaxDriverBytes + 2, MEM_BIG );
  memcpy( big, text, len );
  memset( big + len - 2, ' ', kMaxDriverBytes + 1 - len );  // the closing brace moves past 16384 bytes
  memcpy( big + kMaxDriverBytes - 1, "}\n", 2 );
  snprintf( req, sizeof req, "{'cmd':'drv.install','x':%u}", linkEnvUpload( USB, big, kMaxDriverBytes + 1 ) );
  TEST_ASSERT_EQUAL_STRING( "too_large", linkEnvErr( USB, req ) );
  memFree( big );
  memFree( text );
  cJSON * r = linkEnvOk( USB, "{'cmd':'drv.list'}" );
  TEST_ASSERT_NULL( cJSON_GetObjectItem( cJSON_GetArrayItem( r, 0 ), "code" ) );
  TEST_ASSERT_NULL( cJSON_GetObjectItem( cJSON_GetArrayItem( r, 0 ), "bytes" ) );
  cJSON_Delete( r );
}

static void test_install_and_remove( void ) {

  char   req[96];
  char * v2 = sht40As( "90.0.0" );
  snprintf( req, sizeof req, "{'cmd':'drv.install','x':%u}", uploadText( v2 ) );
  linkEnvClear( USB );
  cJSON * r = linkEnvOk( USB, req );
  TEST_ASSERT_EQUAL_STRING( "90.0.0", str( r, "version" ) );
  TEST_ASSERT_TRUE( cJSON_IsTrue( cJSON_GetObjectItem( r, "replaced" ) ) );
  cJSON_Delete( r );
  harnessRun( 20 );
  TEST_ASSERT_NOT_NULL( linkEnvFind( USB, "\"k\":\"catalog.changed\",\"hash\":\"" ) );
  snprintf( req, sizeof req, "{'cmd':'drv.install','x':%u}", uploadText( v2 ) );
  TEST_ASSERT_EQUAL_STRING( "exists", linkEnvErr( USB, req ) );
  snprintf( req, sizeof req, "{'cmd':'drv.install','x':%u,'force':true}", uploadText( v2 ) );
  cJSON_Delete( linkEnvOk( USB, req ) );
  memFree( v2 );
  reboot();  // installed drivers come back from /drv
  r = linkEnvOk( USB, "{'cmd':'drv.list'}" );
  const cJSON * it;
  bool          installed = false;
  cJSON_ArrayForEach( it, r ) {

    installed = installed || ( 0 == strcmp( str( it, "id" ), "sht40" ) && 0 == strcmp( str( it, "source" ), "installed" ) &&
                               0 == strcmp( str( it, "version" ), "90.0.0" ) );
  }
  TEST_ASSERT_TRUE( installed );
  cJSON_Delete( r );
  harnessLoad( "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'air','type':'drv:sht40'}],'links':[]}" );
  TEST_ASSERT_EQUAL_STRING( "in_use", linkEnvErr( USB, "{'cmd':'drv.remove','id':'sht40'}" ) );
  harnessLoad( "{'caznic':1,'id':'e','name':'E','nodes':[],'links':[]}" );
  harnessRun( 50 );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'drv.remove','id':'sht40'}" ) );
  TEST_ASSERT_EQUAL_STRING( "refused", linkEnvErr( USB, "{'cmd':'drv.remove','id':'sht40'}" ) );  // the bundled one
  reboot();
  r = linkEnvOk( USB, "{'cmd':'drv.read','id':'sht40'}" );
  char * doc = linkEnvDownload( USB, r );
  char want[40];
  snprintf( want, sizeof want, "\"version\": \"%s\"", s_bundled );
  TEST_ASSERT_NOT_NULL( strstr( doc, want ) );
  free( doc );
  cJSON_Delete( r );
}

static void test_install_reloads_running_graph( void ) {

  char req[96];
  addSht40();
  harnessLoad( "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'air','type':'drv:sht40'}],'links':[]}" );
  harnessRun( 300 );
  char * v2 = sht40As( "90.1.0" );
  snprintf( req, sizeof req, "{'cmd':'drv.install','x':%u}", uploadText( v2 ) );
  memFree( v2 );
  cJSON * r = linkEnvOk( USB, req );
  TEST_ASSERT_TRUE( cJSON_IsTrue( cJSON_GetObjectItem( r, "reloaded" ) ) );
  cJSON_Delete( r );
  harnessRun( 500 );
  GRAPH_EXPECT( "air.temperature", "25" );
}

static void test_broken_installed_driver_is_skipped( void ) {

  TEST_ASSERT_EQUAL( ERR_OK, halFsWrite( "/drv/broken.json", "{\"caznic_driver\":1", 18 ) );
  reboot();
  cJSON * r = linkEnvOk( USB, "{'cmd':'sys.log','n':40}" );
  char *  t = cJSON_PrintUnformatted( r );
  TEST_ASSERT_NOT_NULL( strstr( t, "Installed driver broken not loaded" ) );
  cJSON_free( t );
  cJSON_Delete( r );
}

// ---------------------------------------------------------------- sim.*

static void test_sim_commands( void ) {

  cJSON * r = linkEnvOk( USB, "{'cmd':'sim.set','battery_v':14.8,'ntc_c':null,'motor':{'tacho':false}}" );
  TEST_ASSERT_NUM( 14.8, cJSON_GetNumberValue( cJSON_GetObjectItem( r, "battery_v" ) ), 0.001 );
  TEST_ASSERT_TRUE( cJSON_IsNull( cJSON_GetObjectItem( r, "ntc_c" ) ) );
  cJSON_Delete( r );
  TEST_ASSERT_FALSE( plantCfg()->tacho );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'sim.set','fault':'meteor'}" ) );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'sim.set','fault':'overcurrent'}" ) );
  harnessRun( 50 );
  TEST_ASSERT_EQUAL( PLANT_FAULT_OVERCURRENT, plantCfg()->fault );
  addSht40();
  TEST_ASSERT_EQUAL_STRING( "exists", linkEnvErr( USB, "{'cmd':'sim.device.add','driver':'sht40','addr':'0x44'}" ) );
  TEST_ASSERT_EQUAL_STRING( "not_found", linkEnvErr( USB, "{'cmd':'sim.device.add','driver':'nope','addr':'0x30'}" ) );
  r = linkEnvOk( USB, "{'cmd':'sim.get'}" );
  TEST_ASSERT_EQUAL_STRING( "sht40", str( cJSON_GetArrayItem( cJSON_GetObjectItem( r, "devices" ), 0 ), "driver" ) );
  TEST_ASSERT_EQUAL_STRING( "overcurrent", str( r, "fault" ) );
  cJSON_Delete( r );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'sim.device.remove','addr':'0x44'}" ) );
  TEST_ASSERT_EQUAL_STRING( "not_found", linkEnvErr( USB, "{'cmd':'sim.device.remove','addr':'0x44'}" ) );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'sim.inject','port':'speed.value','value':100}" ) );
  harnessRun( 3000 );  // stays forced beyond an override's lifetime
  GRAPH_EXPECT( "speed.value", "100" );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'sim.inject','port':'speed.value','value':null}" ) );
  harnessRun( 20 );
  GRAPH_EXPECT( "speed.value", "30" );
  r = linkEnvOk( USB, "{'cmd':'sim.time','speed':4}" );
  TEST_ASSERT_NUM( 4, cJSON_GetNumberValue( cJSON_GetObjectItem( r, "speed" ) ), 0 );
  cJSON_Delete( r );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_scan );
  RUN_TEST( test_scan_finds_a_multiplexer );
  RUN_TEST( test_scan_matches_the_native_matrix );
  RUN_TEST( test_xfer_and_refusals );
  RUN_TEST( test_list_and_read );
  RUN_TEST( test_check );
  RUN_TEST( test_test_run );
  RUN_TEST( test_test_actuator );
  RUN_TEST( test_test_from_upload );
  RUN_TEST( test_declarative_with_wasm_and_manifest_cap );
  RUN_TEST( test_install_and_remove );
  RUN_TEST( test_install_reloads_running_graph );
  RUN_TEST( test_broken_installed_driver_is_skipped );
  RUN_TEST( test_sim_commands );
  return UNITY_END();
}
