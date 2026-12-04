// test_code_e2e.c – The end-to-end chain of the M23 contract (§4 item 5) on the simulated device, through the link
// protocol, with the SDK's examples demo_servo and demo_counter on the VM and a register device at 0x40 that answers
// demo_servo's detect (reg 2 = E2, reg 5 = E0). Needs the VM and A's modules (testCodeReady).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/codec.h"
#include "base/json.h"
#include "base/mem.h"
#include "fake_i2c.h"
#include "graph/runtime.h"
#include "link_env.h"
#include "services/kvstore.h"
#include "sim_harness.h"
#include "test_env.h"
#include "unity.h"

#define USB     LINK_USB
#define SERVO   "sdk/examples/demo_servo"
#define COUNTER "sdk/examples/demo_counter"

static fake_regs_t s_dev;

void setUp( void ) {

  harnessSetUp();
  memset( &s_dev, 0, sizeof s_dev );
  s_dev.regs[0x02] = 0xE2;
  s_dev.regs[0x05] = 0xE0;
  linkEnvOpen( USB );
}

// Assertions come last: after a test was ignored (testCodeReady) the first one ends tearDown.
void tearDown( void ) { harnessTearDown(); }

// Writes the device at 0x40 received since clearWrites, as "w 00 20; w FD 10" (reads and write-reads left out). The
// device records them itself: the bus log keeps only the last kFakeI2cLog transfers, and the board's own INA reads
// at 0x45 push older ones out within seconds, before a 5 s retry could be seen.
static char s_writes[2048];
static bool s_writesFull;

static err_t servoXfer( void * t_ctx, const uint8_t * t_w, size_t t_wn, uint8_t * t_r, size_t t_rn ) {

  size_t n = strlen( s_writes );
  if ( t_wn && !t_rn ) {

    s_writesFull = s_writesFull || n + 4 + 3 * t_wn >= sizeof s_writes;
    for ( size_t b = 0; b < t_wn && !s_writesFull; ++b ) {

      n += (size_t)snprintf( s_writes + n, sizeof s_writes - n, "%s %02X", b ? "" : n ? "; w" : "w", t_w[b] );
    }
  }
  return fakeRegsXfer( t_ctx, t_w, t_wn, t_r, t_rn );
}

static void clearWrites( void ) {

  s_writes[0]  = 0;
  s_writesFull = false;
}

static const char * logText( void ) {

  TEST_ASSERT_FALSE_MESSAGE( s_writesFull, "more writes than the test keeps" );
  return s_writes;
}

static void addDevice( void ) {

  clearWrites();
  TEST_ASSERT_TRUE( fakeI2cAdd( -1, 0x40, servoXfer, &s_dev ) );
}

static const node_ctx_t * node( const char * t_id ) {

  const graph_t * g = runtimeGraph();
  int             k = graphFindNode( g, t_id );
  TEST_ASSERT_TRUE_MESSAGE( k >= 0, t_id );
  return &g->nodes[k];
}

static const char * errCode( const char * t_id ) { return node( t_id )->hasErr ? node( t_id )->err.code : ""; }

static const char * req( const char * t_fmt, unsigned t_a, unsigned t_b ) {

  static char out[256];
  snprintf( out, sizeof out, t_fmt, t_a, t_b );
  return out;
}

// Uploads <dir>/driver.json and <dir>/<id>.wasm and installs them (force); returns the result.
static cJSON * installPkg( const char * t_dir, const char * t_id ) {

  char   path[128];
  size_t jl, wl;
  snprintf( path, sizeof path, "%s/driver.json", t_dir );
  char * json = testReadFile( path, &jl );
  snprintf( path, sizeof path, "%s/%s.wasm", t_dir, t_id );
  char *   wasm = testReadFile( path, &wl );
  unsigned x    = linkEnvUpload( USB, json, jl );
  unsigned w    = linkEnvUpload( USB, wasm, wl );
  cJSON *  r    = linkEnvOk( USB, req( "{'cmd':'drv.install','x':%u,'wasm':%u,'force':true}", x, w ) );
  memFree( json );
  memFree( wasm );
  return r;
}

static void graphLoad( const char * t_json ) {

  char * text = graphEnvJson( t_json );
  char   r[64];
  snprintf( r, sizeof r, "{'cmd':'graph.load','x':%u}", linkEnvUpload( USB, text, strlen( text ) ) );
  memFree( text );
  cJSON_Delete( linkEnvOk( USB, r ) );
}

static void setConst( const char * t_node, int t_value ) {

  char r[96];
  snprintf( r, sizeof r, "{'cmd':'graph.param','node':'%s','param':'value','value':%d}", t_node, t_value );
  cJSON_Delete( linkEnvOk( USB, r ) );
}

// Runs with the app's heartbeat (a ping every second). Silent for kSessionTimeoutMs, the link counts as lost, and an
// armed preview then holds its actuators: no retry would start.
static void runLinked( uint32_t t_ms ) {

  for ( uint32_t left = t_ms; left; ) {

    uint32_t step = left < 1000 ? left : 1000;
    harnessRun( step );
    left -= step;
    cJSON_Delete( linkEnvOk( USB, "{'cmd':'ping'}" ) );
  }
}

static void test_servo_chain( void ) {

  if ( !testCodeReady( SERVO "/driver.json " SERVO "/demo_servo.wasm" ) ) {

    return;
  }
  addDevice();
  // 1. hello has code
  cJSON *       r    = linkEnvOk( USB, "{'cmd':'hello','control':true}" );
  bool          caps = false;
  const cJSON * it;
  cJSON_ArrayForEach( it, jsonGet( r, "caps" ) ) {

    caps = caps || 0 == strcmp( it->valuestring, "code" );
  }
  TEST_ASSERT_TRUE( caps );
  cJSON_Delete( r );
  // 2. install; reinstalling with force finds the module already on the device
  cJSON_Delete( installPkg( SERVO, "demo_servo" ) );
  size_t wl;
  char * wasm = testReadFile( SERVO "/demo_servo.wasm", &wl );
  char   sha[kSha256Hex + 1], put[200];
  codecSha256Hex( wasm, wl, sha );
  snprintf( put, sizeof put, "{'cmd':'xfer.put','size':%u,'crc':'%08x','sha256':'%s'}", (unsigned)wl,
            (unsigned)codecCrc32( 0, wasm, wl ), sha );
  memFree( wasm );
  r = linkEnvOk( USB, put );
  TEST_ASSERT_TRUE( cJSON_IsTrue( jsonGet( r, "have" ) ) );
  unsigned w = (unsigned)jsonNum( r, "x", 0 );
  cJSON_Delete( r );
  size_t jl;
  char * json = testReadFile( SERVO "/driver.json", &jl );
  r           = linkEnvOk( USB, req( "{'cmd':'drv.install','x':%u,'wasm':%u,'force':true}", linkEnvUpload( USB, json, jl ), w ) );
  TEST_ASSERT_TRUE( cJSON_IsTrue( jsonGet( r, "replaced" ) ) );
  cJSON_Delete( r );
  memFree( json );
  // 3. angle 90 in an armed preview
  graphLoad( "{'caznic':1,'id':'e2e','name':'E2E','nodes':[{'id':'a','type':'const_num','params':{'value':90}},"
             "{'id':'k','type':'const_num','params':{'value':0}},{'id':'v','type':'drv:demo_servo'}],"
             "'links':[['a.out','v.angle'],['k.out','v.fault']]}" );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'safety.arm','armed':true}" ) );
  harnessRun( 500 );
  TEST_ASSERT_EQUAL_INT( NODE_OK, harnessNodeState( "v" ) );
  TEST_ASSERT_EQUAL_HEX8_ARRAY( ( (const uint8_t[]){ 0x00, 0x00, 0x33, 0x01 } ), &s_dev.regs[0x06], 4 );
  GRAPH_EXPECT( "v.mode1", "32" );
  // 4. STOP: the host's bytes, then drv_safe; mode1 stays live; nothing is written; the release starts again
  clearWrites();
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'safety.stop'}" ) );
  harnessRun( 300 );
  TEST_ASSERT_EQUAL_STRING( "w FD 10; w 00 10", logText() );
  GRAPH_EXPECT( "v.mode1", "16" );
  setConst( "a", 45 );
  harnessRun( 300 );
  TEST_ASSERT_EQUAL_STRING( "w FD 10; w 00 10", logText() );
  TEST_ASSERT_EQUAL_HEX8( 0x33, s_dev.regs[0x08] );
  clearWrites();
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'safety.reset'}" ) );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'safety.arm','armed':true}" ) );
  harnessRun( 500 );
  TEST_ASSERT_EQUAL_INT( NODE_OK, harnessNodeState( "v" ) );
  TEST_ASSERT_EQUAL_STRING( "w 00 10; w FE 79; w 00 20; w 01 04; w 06 00 00 00 01", logText() );
  // 5. fault 1: the write runs out of budget; FD 10 at once; error; a retry after 5 s; stopped the third time
  clearWrites();
  setConst( "k", 1 );
  harnessRun( 200 );
  TEST_ASSERT_EQUAL_INT( NODE_ERROR, harnessNodeState( "v" ) );
  TEST_ASSERT_EQUAL_STRING( "budget", errCode( "v" ) );
  TEST_ASSERT_EQUAL_STRING( "write", node( "v" )->err.seq );
  TEST_ASSERT_EQUAL_STRING( "w FD 10", logText() );
  runLinked( 4000 );
  TEST_ASSERT_EQUAL_STRING( "w FD 10", logText() );  // not before 5 s
  runLinked( 1500 );
  TEST_ASSERT_NOT_NULL_MESSAGE( strstr( logText(), "w FD 10; w 00 10; w FE 79" ), logText() );  // a new instance
  runLinked( 5500 );
  TEST_ASSERT_EQUAL_STRING( "stopped", errCode( "v" ) );
}

static int32_t storedLast( void ) {

  kv_store_t * s    = kvstoreOpen( "demo_counter" );
  int32_t      last = -1;
  TEST_ASSERT_EQUAL_INT32( sizeof last, kvstoreGet( s, "last", (uint8_t *)&last, sizeof last ) );
  kvstoreClose( s );
  return last;
}

static void test_counter_trap_and_store( void ) {

  if ( !testCodeReady( COUNTER "/driver.json " COUNTER "/demo_counter.wasm" ) ) {

    return;
  }
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'hello','control':true}" ) );
  cJSON_Delete( installPkg( COUNTER, "demo_counter" ) );
  const char * graph = "{'caznic':1,'id':'e2c','name':'Counter','nodes':[{'id':'k','type':'const_num','params':{'value':0}},"
                       "{'id':'c','type':'drv:demo_counter'}],'links':[['k.out','c.fault']]}";
  graphLoad( graph );
  harnessRun( 300 );
  TEST_ASSERT_EQUAL_INT( NODE_OK, harnessNodeState( "c" ) );
  GRAPH_EXPECT( "c.last", "null" );
  // 6. fault 2 traps (a read out of bounds)
  setConst( "k", 2 );
  harnessRun( 100 );
  TEST_ASSERT_EQUAL_INT( NODE_ERROR, harnessNodeState( "c" ) );
  TEST_ASSERT_EQUAL_STRING( "trap", errCode( "c" ) );
  setConst( "k", 0 );
  harnessRun( 5300 );
  TEST_ASSERT_EQUAL_INT( NODE_OK, harnessNodeState( "c" ) );
  // a reload: drv_stop stores the count, the next drv_init reads it back
  graphLoad( "{'caznic':1,'id':'e2e','name':'Empty','nodes':[],'links':[]}" );
  harnessRun( 100 );
  int32_t last = storedLast();
  TEST_ASSERT_TRUE( last > 0 );
  graphLoad( graph );
  harnessRun( 100 );
  char want[16];
  snprintf( want, sizeof want, "%d", (int)last );
  GRAPH_EXPECT( "c.last", want );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_servo_chain );
  RUN_TEST( test_counter_trap_and_store );
  return UNITY_END();
}
