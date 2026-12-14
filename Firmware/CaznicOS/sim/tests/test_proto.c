// test_proto.c – The link protocol end to end on the simulated device (PLAN §6): framing and errors, sessions with
// control and heartbeat, the preview and its revert, configurations, telemetry and live commands, system commands.
// M23: the limits and caps of code blocks, and the consumer cap of configurations.
// Every exchange goes through linkRxBytes and the captured TX bytes, like a real transport.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/mem.h"
#include "caznic/limits.h"
#include "link_env.h"
#include "sim_harness.h"
#include "unity.h"
#include "vm/drvvm.h"

#define USB LINK_USB
#define BLE LINK_BLE

static const char kSmall[] =
  "{'caznic':1,'id':'small','name':'Small','nodes':["
  "{'id':'k','type':'const_num','params':{'value':42}},"
  "{'id':'m','type':'math','params':{'op':'multiply','b':2}}],"
  "'links':[['k.out','m.a']]}";

void setUp( void ) { harnessSetUp(); }

void tearDown( void ) {

  TEST_ASSERT_LESS_THAN_UINT32( kLineMax, linkEnvLongest( USB ) );
  TEST_ASSERT_LESS_THAN_UINT32( kLineMax, linkEnvLongest( BLE ) );
  harnessTearDown();
}

static char * quoted( const char * t_singleQuoted ) {

  size_t n   = strlen( t_singleQuoted );
  char * out = malloc( n + 1 );
  for ( size_t k = 0; k <= n; ++k ) {

    out[k] = '\'' == t_singleQuoted[k] ? '"' : t_singleQuoted[k];
  }
  return out;
}

static unsigned upload( hal_link_t t_link, const char * t_singleQuoted ) {

  char *   text = quoted( t_singleQuoted );
  unsigned x    = linkEnvUpload( t_link, text, strlen( text ) );
  free( text );
  return x;
}

static void hello( hal_link_t t_link, bool t_control ) {

  linkEnvOpen( t_link );
  cJSON * r = linkEnvOk( t_link, t_control ? "{'cmd':'hello','control':true}" : "{'cmd':'hello'}" );
  TEST_ASSERT_EQUAL( t_control, cJSON_IsTrue( cJSON_GetObjectItem( r, "control" ) ) );
  cJSON_Delete( r );
}

static double num( const cJSON * t_obj, const char * t_key ) { return cJSON_GetNumberValue( cJSON_GetObjectItem( t_obj, t_key ) ); }

static const char * str( const cJSON * t_obj, const char * t_key ) { return cJSON_GetStringValue( cJSON_GetObjectItem( t_obj, t_key ) ); }

static void loadSmall( void ) {

  char     req[96];
  unsigned x = upload( USB, kSmall );
  snprintf( req, sizeof req, "{'cmd':'graph.load','x':%u}", x );
  cJSON_Delete( linkEnvOk( USB, req ) );
}

// ---------------------------------------------------------------- framing and errors

static void test_hello( void ) {

  linkEnvOpen( USB );
  cJSON * r = linkEnvOk( USB, "{'cmd':'hello'}" );
  TEST_ASSERT_EQUAL( 1, num( r, "proto" ) );
  TEST_ASSERT_EQUAL_STRING( "main-pcb-v2", str( r, "board" ) );
  TEST_ASSERT_EQUAL_STRING( "sim", cJSON_GetArrayItem( cJSON_GetObjectItem( r, "caps" ), 1 )->valuestring );
  TEST_ASSERT_EQUAL( kLineMax, num( cJSON_GetObjectItem( r, "limits" ), "line" ) );
  TEST_ASSERT_EQUAL( 196608, num( cJSON_GetObjectItem( r, "limits" ), "xfer" ) );  // code modules (M23)
  TEST_ASSERT_EQUAL( 196608, num( cJSON_GetObjectItem( r, "limits" ), "wasm_bytes" ) );
  TEST_ASSERT_EQUAL( 4, num( cJSON_GetObjectItem( r, "limits" ), "code_packages" ) );
  TEST_ASSERT_EQUAL( 6, num( cJSON_GetObjectItem( r, "limits" ), "code_nodes" ) );
  bool          code = false;
  const cJSON * cap;
  cJSON_ArrayForEach( cap, cJSON_GetObjectItem( r, "caps" ) ) {

    code = code || 0 == strcmp( cap->valuestring, "code" );
  }
  TEST_ASSERT_EQUAL( vmAvailable(), code );
  TEST_ASSERT_EQUAL( vmAvailable(), NULL != cJSON_GetObjectItem( r, "code" ) );
  TEST_ASSERT_EQUAL( 8, strlen( str( r, "catalog_hash" ) ) );
  TEST_ASSERT_TRUE( cJSON_IsNull( cJSON_GetObjectItem( r, "boot_note" ) ) );
  TEST_ASSERT_TRUE( cJSON_IsFalse( cJSON_GetObjectItem( r, "safe_mode" ) ) );
  TEST_ASSERT_TRUE( cJSON_IsFalse( cJSON_GetObjectItem( r, "control" ) ) );
  cJSON_Delete( r );
  r = linkEnvOk( USB, "{'cmd':'ping'}" );
  TEST_ASSERT_TRUE( num( r, "ms" ) > 0 );
  cJSON_Delete( r );
}

static void test_request_errors( void ) {

  linkEnvOpen( USB );
  TEST_ASSERT_EQUAL_STRING( "unknown_cmd", linkEnvErr( USB, "{'cmd':'nope'}" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'x':1}" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'cfg.read','id':'Bad Id'}" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'sys.log','n':'many'}" ) );
  TEST_ASSERT_EQUAL_STRING( "not_found", linkEnvErr( USB, "{'cmd':'cfg.read','id':'missing'}" ) );
  linkEnvSendRaw( USB, "{\"req\":5,\"cmd\"\n", 15 );  // broken JSON: no req to echo
  linkEnvSendRaw( USB, "not a request\n", 14 );      // ignored (not a '{' line)
  linkEnvSendRaw( USB, "{\"req\":6,\"cmd\":\"override.set\",\"value\":1e999}\n", 45 );  // infinity is no number
  harnessRun( 20 );
  TEST_ASSERT_EQUAL( 2, linkEnvCount( USB, "\"code\":\"bad_json\"" ) );
  TEST_ASSERT_NULL( linkEnvFind( USB, "not a request" ) );
  // An overlong line is answered with too_large, and the next line works again.
  char * big = malloc( 3000 );
  memset( big, ' ', 3000 );
  big[0] = '{';
  big[2999] = '\n';
  linkEnvSendRaw( USB, big, 1500 );
  harnessRun( 10 );
  linkEnvSendRaw( USB, big + 1500, 1500 );
  free( big );
  harnessRun( 20 );
  TEST_ASSERT_EQUAL( 1, linkEnvCount( USB, "\"code\":\"too_large\"" ) );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'ping'}" ) );
}

static void test_req_echo( void ) {

  linkEnvOpen( USB );
  cJSON * res = linkEnvRequest( USB, "{'req':77,'cmd':'ping','id':'kept as an argument'}" );
  TEST_ASSERT_EQUAL( 77, num( res, "req" ) );
  TEST_ASSERT_TRUE( cJSON_IsTrue( cJSON_GetObjectItem( res, "ok" ) ) );
  cJSON_Delete( res );
}

// ---------------------------------------------------------------- sessions and control

static void test_control( void ) {

  hello( USB, true );
  hello( BLE, false );
  TEST_ASSERT_EQUAL_STRING( "busy", linkEnvErr( BLE, "{'cmd':'cfg.activate','id':'default'}" ) );
  cJSON_Delete( linkEnvOk( BLE, "{'cmd':'cfg.list'}" ) );   // reading is fine
  cJSON_Delete( linkEnvOk( BLE, "{'cmd':'safety.stop'}" ) );  // stop works from any link
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'safety.reset'}" ) );
  cJSON * r = linkEnvOk( BLE, "{'cmd':'hello','control':true}" );
  TEST_ASSERT_TRUE( cJSON_IsTrue( cJSON_GetObjectItem( r, "control" ) ) );
  cJSON_Delete( r );
  harnessRun( 20 );
  TEST_ASSERT_NOT_NULL( linkEnvFind( USB, "\"k\":\"session\",\"what\":\"control_lost\"" ) );
  TEST_ASSERT_EQUAL_STRING( "busy", linkEnvErr( USB, "{'cmd':'safety.reset'}" ) );
  cJSON_Delete( linkEnvOk( BLE, "{'cmd':'safety.reset'}" ) );
}

static void test_no_holder_allows_changes( void ) {

  hello( USB, false );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'safety.reset'}" ) );
}

static void test_heartbeat( void ) {

  hello( USB, true );
  hello( BLE, false );
  for ( int k = 0; k < 5; ++k ) {

    harnessRun( 1000 );
    cJSON_Delete( linkEnvOk( BLE, "{'cmd':'ping'}" ) );  // BLE stays, USB goes silent
  }
  TEST_ASSERT_NOT_NULL( linkEnvFind( BLE, "\"msg\":\"USB link lost\"" ) );
  cJSON_Delete( linkEnvOk( BLE, "{'cmd':'safety.reset'}" ) );  // nobody holds control any more
}

static void test_lapsed_session_is_told( void ) {

  hello( USB, true );
  harnessRun( 3500 );  // the app went quiet; the link stays up
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'ping'}" ) );
  harnessRun( 20 );
  TEST_ASSERT_EQUAL( 1, linkEnvCount( USB, "\"k\":\"session\",\"what\":\"expired\"" ) );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'ping'}" ) );  // told once
  harnessRun( 20 );
  TEST_ASSERT_EQUAL( 1, linkEnvCount( USB, "\"what\":\"expired\"" ) );
  cJSON * r = linkEnvOk( USB, "{'cmd':'hello','control':true}" );
  TEST_ASSERT_TRUE( cJSON_IsTrue( cJSON_GetObjectItem( r, "control" ) ) );
  cJSON_Delete( r );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'safety.reset'}" ) );

  // A hello right after the silence is already the answer: no notice for it.
  linkEnvClear( USB );
  harnessRun( 3500 );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'hello','control':true}" ) );
  harnessRun( 20 );
  TEST_ASSERT_EQUAL( 0, linkEnvCount( USB, "\"what\":\"expired\"" ) );

  // A new connection starts with hello: no notice.
  linkEnvClose( USB );
  harnessRun( 20 );
  linkEnvOpen( USB );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'hello','control':true}" ) );
  harnessRun( 20 );
  TEST_ASSERT_EQUAL( 0, linkEnvCount( USB, "\"what\":\"expired\"" ) );

  // A short USB blip the app did not notice (its port stayed open): the next request is told, as after a silence.
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'sub.set','ports':'*','hz':10}" ) );
  linkEnvClose( USB );
  harnessRun( 20 );
  linkEnvOpen( USB );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'ping'}" ) );
  harnessRun( 20 );
  TEST_ASSERT_EQUAL( 1, linkEnvCount( USB, "\"what\":\"expired\"" ) );
}

static void test_disconnect_ends_session( void ) {

  hello( USB, true );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'override.set','port':'speed.value','value':100,'ttl_ms':5000}" ) );
  harnessRun( 20 );
  GRAPH_EXPECT( "speed.value", "100" );
  linkEnvClose( USB );
  harnessRun( 20 );
  GRAPH_EXPECT( "speed.value", "30" );  // overrides end with the session
}

// ---------------------------------------------------------------- preview

static void test_preview_and_save( void ) {

  hello( USB, true );
  hello( BLE, false );
  cJSON_Delete( linkEnvOk( BLE, "{'cmd':'sub.set','hz':0,'sys_hz':10}" ) );
  linkEnvClear( USB );
  loadSmall();
  harnessRun( 200 );
  GRAPH_EXPECT( "m.out", "84" );
  TEST_ASSERT_NOT_NULL( linkEnvFind( BLE, "\"k\":\"graph.changed\"" ) );
  TEST_ASSERT_NULL( linkEnvFind( USB, "\"k\":\"graph.changed\"" ) );  // not echoed to the cause
  TEST_ASSERT_NOT_NULL( linkEnvFind( BLE, "\"cfg\":\"default\",\"preview\":true" ) );
  cJSON * r = linkEnvOk( USB, "{'cmd':'graph.param','node':'k','param':'value','value':5}" );
  cJSON_Delete( r );
  harnessRun( 20 );
  GRAPH_EXPECT( "m.out", "10" );
  r          = linkEnvOk( USB, "{'cmd':'graph.get'}" );
  char * doc = linkEnvDownload( USB, r );
  TEST_ASSERT_TRUE( cJSON_IsTrue( cJSON_GetObjectItem( r, "preview" ) ) );
  TEST_ASSERT_NOT_NULL( strstr( doc, "\"value\":5" ) );
  free( doc );
  cJSON_Delete( r );
  r = linkEnvOk( USB, "{'cmd':'cfg.save','id':'small'}" );
  TEST_ASSERT_EQUAL_STRING( "small", str( r, "id" ) );
  cJSON_Delete( r );
  harnessRun( 200 );
  TEST_ASSERT_NOT_NULL( linkEnvFind( BLE, "\"cfg\":\"small\",\"preview\":false" ) );
  simDeviceReboot();  // the saved configuration is the active one after a reset
  harnessRun( 20 );
  GRAPH_EXPECT( "m.out", "10" );
}

static void test_dry_and_invalid_load( void ) {

  char     req[96];
  hello( USB, true );
  unsigned x = upload( USB, "{'caznic':1,'id':'bad','name':'Bad','nodes':[{'id':'a','type':'nope'}],'links':[]}" );
  snprintf( req, sizeof req, "{'cmd':'graph.load','x':%u,'dry':true}", x );
  cJSON * r = linkEnvOk( USB, req );
  TEST_ASSERT_TRUE( cJSON_GetArraySize( cJSON_GetObjectItem( r, "problems" ) ) > 0 );
  cJSON_Delete( r );
  x = upload( USB, "{'caznic':1,'id':'bad','name':'Bad','nodes':[{'id':'a','type':'nope'}],'links':[]}" );
  snprintf( req, sizeof req, "{'cmd':'graph.load','x':%u}", x );
  cJSON * res = linkEnvRequest( USB, req );
  TEST_ASSERT_EQUAL_STRING( "invalid_graph", str( cJSON_GetObjectItem( res, "err" ), "code" ) );
  TEST_ASSERT_TRUE( cJSON_IsArray( cJSON_GetObjectItem( cJSON_GetObjectItem( res, "err" ), "details" ) ) );
  cJSON_Delete( res );
  GRAPH_EXPECT( "speed.value", "30" );  // the default still runs
  snprintf( req, sizeof req, "{'cmd':'graph.load','x':%u}", x );
  TEST_ASSERT_EQUAL_STRING( "expired", linkEnvErr( USB, req ) );  // the upload was consumed
}

static void test_preview_reverts_without_app( void ) {

  hello( USB, true );
  loadSmall();
  harnessRun( 100 );
  GRAPH_EXPECT( "m.out", "84" );
  harnessRun( 3500 );  // heartbeat lost
  GRAPH_EXPECT( "m.out", "84" );
  harnessRun( 9000 );  // within the grace time
  GRAPH_EXPECT( "m.out", "84" );
  harnessRun( 1000 );
  GRAPH_EXPECT( "speed.value", "30" );  // default again
}

static void test_preview_survives_quick_reconnect( void ) {

  hello( USB, true );
  loadSmall();
  harnessRun( 4000 );
  hello( USB, true );  // the app is back within 10 s
  for ( int k = 0; k < 6; ++k ) {

    harnessRun( 2000 );
    cJSON_Delete( linkEnvOk( USB, "{'cmd':'ping'}" ) );
  }
  GRAPH_EXPECT( "m.out", "84" );
}

static void test_preview_inhibits_outputs( void ) {

  hello( USB, true );
  loadSmall();
  cJSON * r = linkEnvOk( USB, "{'cmd':'safety.arm','armed':true}" );
  TEST_ASSERT_TRUE( cJSON_IsTrue( cJSON_GetObjectItem( r, "armed" ) ) );
  cJSON_Delete( r );
  r = linkEnvOk( USB, "{'cmd':'cfg.revert'}" );
  cJSON_Delete( r );
  harnessRun( 20 );
  GRAPH_EXPECT( "speed.value", "30" );
}

// ---------------------------------------------------------------- configurations

// Uploads may be as large as a code module; a configuration is still capped at kMaxConfigBytes by its consumer.
static void test_cfg_size_cap( void ) {

  hello( USB, true );
  size_t n   = kMaxConfigBytes + 64;
  char * doc = memAlloc( n + 1, MEM_BIG );
  char * src = quoted( kSmall );
  size_t len = strlen( src );
  memcpy( doc, src, len - 1 );
  memset( doc + len - 1, ' ', n - len );
  doc[n - 1] = '}';
  doc[n]     = 0;
  free( src );
  char req[96];
  snprintf( req, sizeof req, "{'cmd':'cfg.write','x':%u}", linkEnvUpload( USB, doc, n ) );
  TEST_ASSERT_EQUAL_STRING( "too_large", linkEnvErr( USB, req ) );
  memFree( doc );
}

static void test_cfg_lifecycle( void ) {

  char     req[128];
  hello( USB, true );
  unsigned x = upload( USB, kSmall );
  snprintf( req, sizeof req, "{'cmd':'cfg.write','x':%u}", x );
  cJSON_Delete( linkEnvOk( USB, req ) );
  harnessRun( 20 );
  TEST_ASSERT_NOT_NULL( linkEnvFind( USB, "\"k\":\"cfg.changed\",\"what\":\"list\"" ) );
  GRAPH_EXPECT( "speed.value", "30" );  // written, not activated
  cJSON * r = linkEnvOk( USB, "{'cmd':'cfg.list'}" );
  TEST_ASSERT_EQUAL( 2, cJSON_GetArraySize( cJSON_GetObjectItem( r, "items" ) ) );
  cJSON_Delete( r );
  r          = linkEnvOk( USB, "{'cmd':'cfg.read','id':'small'}" );
  char * doc = linkEnvDownload( USB, r );
  char * exp = quoted( kSmall );
  TEST_ASSERT_EQUAL_STRING( exp, doc );
  free( exp );
  free( doc );
  cJSON_Delete( r );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'cfg.activate','id':'small'}" ) );
  harnessRun( 20 );
  GRAPH_EXPECT( "m.out", "84" );
  TEST_ASSERT_EQUAL_STRING( "in_use", linkEnvErr( USB, "{'cmd':'cfg.delete','id':'small'}" ) );
  TEST_ASSERT_EQUAL_STRING( "refused", linkEnvErr( USB, "{'cmd':'cfg.delete','id':'default'}" ) );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'cfg.rename','id':'small','name':'Tiny','new_id':'tiny'}" ) );
  r = linkEnvOk( USB, "{'cmd':'cfg.list'}" );
  TEST_ASSERT_EQUAL_STRING( "tiny", str( r, "active" ) );
  cJSON_Delete( r );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'cfg.activate','id':'default'}" ) );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'cfg.delete','id':'tiny'}" ) );
  TEST_ASSERT_EQUAL_STRING( "not_found", linkEnvErr( USB, "{'cmd':'cfg.delete','id':'tiny'}" ) );
}

static void test_cfg_write_invalid( void ) {

  char     req[128];
  hello( USB, true );
  unsigned x = upload( USB, "{'caznic':1,'id':'x','name':'X','nodes':[{'id':'k','type':'const_num','params':{'value':'no'}}],'links':[]}" );
  snprintf( req, sizeof req, "{'cmd':'cfg.write','x':%u,'activate':true}", x );
  TEST_ASSERT_EQUAL_STRING( "invalid_graph", linkEnvErr( USB, req ) );
  cJSON * r = linkEnvOk( USB, "{'cmd':'cfg.list'}" );
  TEST_ASSERT_EQUAL( 1, cJSON_GetArraySize( cJSON_GetObjectItem( r, "items" ) ) );
  cJSON_Delete( r );
}

static void test_catalog_get( void ) {

  hello( USB, false );
  cJSON * r   = linkEnvOk( USB, "{'cmd':'catalog.get'}" );
  char *  doc = linkEnvDownload( USB, r );
  TEST_ASSERT_EQUAL( 8, strlen( str( r, "hash" ) ) );
  TEST_ASSERT_NOT_NULL( strstr( doc, "\"drv:sht40\"" ) );
  free( doc );
  cJSON_Delete( r );
}

// ---------------------------------------------------------------- telemetry and live commands

static void test_subscription( void ) {

  hello( USB, true );
  cJSON * r = linkEnvOk( USB, "{'cmd':'sub.set','ports':['speed.value','trig.down'],'hz':20,'sys_hz':0}" );
  TEST_ASSERT_EQUAL( 2, cJSON_GetArraySize( cJSON_GetObjectItem( r, "map" ) ) );
  cJSON_Delete( r );
  linkEnvClear( USB );
  harnessRun( 500 );
  int frames = linkEnvCount( USB, "{\"t\":\"val\"" );
  TEST_ASSERT_INT_WITHIN( 2, 10, frames );
  TEST_ASSERT_NOT_NULL( linkEnvFind( USB, "[30,false]" ) );
  TEST_ASSERT_EQUAL_STRING( "not_found", linkEnvErr( USB, "{'cmd':'sub.set','ports':['nope.out']}" ) );
  r = linkEnvOk( USB, "{'cmd':'live.read','ports':['speed.value']}" );
  TEST_ASSERT_EQUAL( 30, num( cJSON_GetObjectItem( r, "v" ), "speed.value" ) );
  cJSON_Delete( r );
}

static void test_sub_map_after_swap( void ) {

  hello( USB, true );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'sub.set','hz':10,'sys_hz':0}" ) );
  loadSmall();
  harnessRun( 300 );
  const char * map = linkEnvFind( USB, "\"k\":\"sub.map\"" );
  TEST_ASSERT_NOT_NULL( map );
  TEST_ASSERT_NOT_NULL( strstr( map, "\"m.out\"" ) );
}

// "*" streams the inputs a display block marks live, next to every output: the dashboard draws what is wired in.
static void test_sub_all_streams_live_inputs( void ) {

  static const char kDisplays[] = "{'caznic':1,'id':'disp','name':'Displays','nodes':["
                                  "{'id':'k','type':'const_num','params':{'value':7}},"
                                  "{'id':'chart','type':'dsp_chart'},{'id':'pk','type':'dsp_peak'}],"
                                  "'links':[['k.out','chart.a'],['k.out','pk.value']]}";
  hello( USB, true );
  char     req[96];
  unsigned x = upload( USB, kDisplays );
  snprintf( req, sizeof req, "{'cmd':'graph.load','x':%u}", x );
  cJSON_Delete( linkEnvOk( USB, req ) );
  harnessRun( 50 );
  cJSON * r   = linkEnvOk( USB, "{'cmd':'sub.set','hz':10,'sys_hz':0}" );
  char *  map = cJSON_PrintUnformatted( cJSON_GetObjectItem( r, "map" ) );
  TEST_ASSERT_EQUAL_STRING( "[\"k.out\",\"chart.a\",\"chart.b\",\"chart.c\",\"chart.d\",\"pk.peak\",\"pk.value\"]", map );
  cJSON_free( map );
  cJSON_Delete( r );
  r = linkEnvOk( USB, "{'cmd':'live.read','ports':['chart.a','pk.peak']}" );
  TEST_ASSERT_EQUAL( 7, num( cJSON_GetObjectItem( r, "v" ), "chart.a" ) );
  TEST_ASSERT_EQUAL( 7, num( cJSON_GetObjectItem( r, "v" ), "pk.peak" ) );
  cJSON_Delete( r );
}

static void test_buttons_and_overrides( void ) {

  hello( USB, true );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'input.button','btn':'plus','down':true}" ) );
  harnessRun( 50 );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'input.button','btn':'plus','down':false}" ) );
  harnessRun( 50 );
  GRAPH_EXPECT( "speed.value", "60" );
  TEST_ASSERT_NOT_NULL( linkEnvFind( USB, "\"k\":\"button\",\"btn\":\"plus\",\"down\":true,\"virtual\":true" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'input.button','btn':'boot','down':true}" ) );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'override.set','port':'speed.value','value':100}" ) );
  harnessRun( 20 );
  GRAPH_EXPECT( "speed.value", "100" );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'override.set','port':'speed.value','value':1,'ttl_ms':6000}" ) );
  TEST_ASSERT_EQUAL_STRING( "not_found", linkEnvErr( USB, "{'cmd':'override.set','port':'nope.out','value':1}" ) );
  cJSON * r = linkEnvOk( USB, "{'cmd':'override.clear'}" );
  TEST_ASSERT_TRUE( cJSON_IsTrue( cJSON_GetObjectItem( r, "cleared" ) ) );
  cJSON_Delete( r );
  harnessRun( 20 );
  GRAPH_EXPECT( "speed.value", "60" );
}

static void test_safety_commands( void ) {

  hello( USB, true );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'sub.set','hz':0,'sys_hz':10}" ) );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'safety.stop'}" ) );
  harnessRun( 200 );
  TEST_ASSERT_NOT_NULL( linkEnvFind( USB, "\"stopped\":true" ) );
  cJSON * r = linkEnvOk( USB, "{'cmd':'safety.reset'}" );
  TEST_ASSERT_EQUAL_STRING( "ok", str( r, "state" ) );
  cJSON_Delete( r );
}

static void test_graph_status( void ) {

  hello( USB, false );
  cJSON * r     = linkEnvOk( USB, "{'cmd':'graph.status'}" );
  cJSON * nodes = cJSON_GetObjectItem( r, "nodes" );
  TEST_ASSERT_EQUAL( 7, cJSON_GetArraySize( nodes ) );
  TEST_ASSERT_EQUAL_STRING( "ok", str( cJSON_GetArrayItem( nodes, 0 ), "state" ) );
  TEST_ASSERT_EQUAL_STRING( "btn:trig", cJSON_GetArrayItem( cJSON_GetObjectItem( cJSON_GetArrayItem( nodes, 0 ), "resources" ), 0 )->valuestring );
  cJSON_Delete( r );
}

// ---------------------------------------------------------------- system commands

static void test_sys_settings( void ) {

  hello( USB, true );
  cJSON * r = linkEnvOk( USB, "{'cmd':'sys.set','name':'Bench','protect':{'current_a':12,'cells':4},'ble':{'mode':'button'}}" );
  TEST_ASSERT_EQUAL_STRING( "Bench", str( r, "name" ) );
  TEST_ASSERT_EQUAL( 12, num( cJSON_GetObjectItem( r, "protect" ), "current_a" ) );
  TEST_ASSERT_EQUAL( 30, num( cJSON_GetObjectItem( r, "protect" ), "peak_a" ) );
  TEST_ASSERT_EQUAL( 500, num( cJSON_GetObjectItem( r, "protect" ), "peak_ms" ) );
  cJSON_Delete( r );
  r = linkEnvOk( USB, "{'cmd':'sys.set','protect':{'peak_a':26,'peak_ms':1200}}" );
  TEST_ASSERT_EQUAL( 26, num( cJSON_GetObjectItem( r, "protect" ), "peak_a" ) );
  TEST_ASSERT_EQUAL( 1200, num( cJSON_GetObjectItem( r, "protect" ), "peak_ms" ) );
  cJSON_Delete( r );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'sys.set','protect':{'peak_a':10}}" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'sys.set','protect':{'current_a':30}}" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'sys.set','ble':{'mode':'sometimes'}}" ) );
  simDeviceReboot();
  hello( USB, false );
  r = linkEnvOk( USB, "{'cmd':'sys.get'}" );
  TEST_ASSERT_EQUAL_STRING( "Bench", str( r, "name" ) );
  TEST_ASSERT_EQUAL_STRING( "button", str( cJSON_GetObjectItem( r, "ble" ), "mode" ) );
  TEST_ASSERT_EQUAL( 4, num( cJSON_GetObjectItem( r, "protect" ), "cells" ) );
  TEST_ASSERT_NOT_NULL( cJSON_GetObjectItem( r, "storage" ) );
  cJSON_Delete( r );
}

// The settings reach the Bluetooth link: the name, "always" visible, "button" only for two minutes after PLUS and
// MINUS were held for two seconds, "off" also ends a connection.
static void test_ble_modes( void ) {

  hello( USB, true );
  harnessRun( 20 );
  TEST_ASSERT_EQUAL( HAL_BLE_VISIBLE, halHostBoard()->ble );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'sys.set','name':'Bench','ble':{'mode':'button'}}" ) );
  harnessRun( 20 );
  TEST_ASSERT_EQUAL_STRING( "Bench", halHostBoard()->bleName );
  TEST_ASSERT_EQUAL( HAL_BLE_HIDDEN, halHostBoard()->ble );
  harnessButton( BTN_PLUS, true );
  harnessButton( BTN_MINUS, true );
  harnessRun( 1500 );
  TEST_ASSERT_EQUAL_MESSAGE( HAL_BLE_HIDDEN, halHostBoard()->ble, "not before two seconds" );
  harnessRun( 600 );
  harnessButton( BTN_PLUS, false );
  harnessButton( BTN_MINUS, false );
  harnessRun( 20 );
  TEST_ASSERT_EQUAL( HAL_BLE_VISIBLE, halHostBoard()->ble );
  harnessRun( 119000 );
  TEST_ASSERT_EQUAL( HAL_BLE_VISIBLE, halHostBoard()->ble );
  harnessRun( 2000 );
  TEST_ASSERT_EQUAL( HAL_BLE_HIDDEN, halHostBoard()->ble );
  hello( BLE, false );
  hello( USB, true );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'sys.set','ble':{'mode':'off'}}" ) );
  harnessRun( 20 );
  TEST_ASSERT_EQUAL( HAL_BLE_OFF, halHostBoard()->ble );
  TEST_ASSERT_FALSE( halLinkConnected( LINK_BLE ) );
}

static void test_sys_log( void ) {

  hello( USB, false );
  cJSON * r     = linkEnvOk( USB, "{'cmd':'sys.log','n':5}" );
  cJSON * lines = cJSON_GetObjectItem( r, "lines" );
  TEST_ASSERT_TRUE( cJSON_GetArraySize( lines ) >= 1 );
  TEST_ASSERT_NOT_NULL( str( cJSON_GetArrayItem( lines, 0 ), "msg" ) );
  cJSON_Delete( r );
}

static void test_reboot_and_safe_mode( void ) {

  hello( USB, true );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'sys.reboot','mode':'safe'}" ) );
  harnessRun( 600 );
  TEST_ASSERT_EQUAL( 1, halHostBoard()->resetRequests );
  hello( USB, false );
  cJSON * r = linkEnvOk( USB, "{'cmd':'hello'}" );
  TEST_ASSERT_TRUE( cJSON_IsTrue( cJSON_GetObjectItem( r, "safe_mode" ) ) );
  TEST_ASSERT_NOT_NULL( strstr( str( r, "boot_note" ), "Safe mode" ) );
  cJSON_Delete( r );
  r = linkEnvOk( USB, "{'cmd':'graph.status'}" );
  TEST_ASSERT_EQUAL( 0, cJSON_GetArraySize( cJSON_GetObjectItem( r, "nodes" ) ) );
  cJSON_Delete( r );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'sys.reboot','mode':'later'}" ) );
}

static void test_factory_reset( void ) {

  char     req[96];
  hello( USB, true );
  unsigned x = upload( USB, kSmall );
  snprintf( req, sizeof req, "{'cmd':'cfg.write','x':%u}", x );
  cJSON_Delete( linkEnvOk( USB, req ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'sys.factory_reset'}" ) );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'sys.factory_reset','confirm':'erase'}" ) );
  harnessRun( 600 );
  hello( USB, false );
  cJSON * r = linkEnvOk( USB, "{'cmd':'cfg.list'}" );
  TEST_ASSERT_EQUAL( 1, cJSON_GetArraySize( cJSON_GetObjectItem( r, "items" ) ) );
  cJSON_Delete( r );
}

static void test_sleep_and_wake( void ) {

  hello( USB, true );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'sys.sleep'}" ) );
  harnessRun( 600 );
  TEST_ASSERT_TRUE( simDeviceAsleep() );
  harnessRun( 1000 );
  TEST_ASSERT_TRUE( simDeviceAsleep() );
  harnessButton( BTN_PLUS, true );
  harnessRun( 100 );
  TEST_ASSERT_FALSE( simDeviceAsleep() );
  harnessButton( BTN_PLUS, false );
  harnessRun( 100 );
  GRAPH_EXPECT( "speed.value", "60" );  // the wake press counted
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_hello );
  RUN_TEST( test_request_errors );
  RUN_TEST( test_req_echo );
  RUN_TEST( test_control );
  RUN_TEST( test_no_holder_allows_changes );
  RUN_TEST( test_heartbeat );
  RUN_TEST( test_lapsed_session_is_told );
  RUN_TEST( test_disconnect_ends_session );
  RUN_TEST( test_preview_and_save );
  RUN_TEST( test_dry_and_invalid_load );
  RUN_TEST( test_preview_reverts_without_app );
  RUN_TEST( test_preview_survives_quick_reconnect );
  RUN_TEST( test_preview_inhibits_outputs );
  RUN_TEST( test_cfg_lifecycle );
  RUN_TEST( test_cfg_size_cap );
  RUN_TEST( test_cfg_write_invalid );
  RUN_TEST( test_catalog_get );
  RUN_TEST( test_subscription );
  RUN_TEST( test_sub_map_after_swap );
  RUN_TEST( test_sub_all_streams_live_inputs );
  RUN_TEST( test_buttons_and_overrides );
  RUN_TEST( test_safety_commands );
  RUN_TEST( test_graph_status );
  RUN_TEST( test_sys_settings );
  RUN_TEST( test_ble_modes );
  RUN_TEST( test_sys_log );
  RUN_TEST( test_reboot_and_safe_mode );
  RUN_TEST( test_factory_reset );
  RUN_TEST( test_sleep_and_wake );
  return UNITY_END();
}
