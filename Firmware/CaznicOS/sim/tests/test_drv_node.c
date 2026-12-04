// test_drv_node.c – Driver nodes in a running graph (PLAN §3.8, §4.3, §5.4, §5.6): the io scheduler starts, polls
// and writes them on the simulated bus; outputs reach the graph; inputs and live parameters reach the device with
// rate limits; three failed polls make a node `missing` and it comes back by itself; start failures retry; swaps
// stop removed nodes and carry kept ones; display nodes flush only changed content; bus settings follow the graph;
// hot plug: probes notice silent nodes, a replugged device is initialised again, a stuck bus is clocked free.
#include <math.h>
#include <string.h>

#include "base/json.h"
#include "base/mem.h"
#include "driver/drv_node.h"
#include "driver/drv_registry.h"
#include "embedded_assets.h"
#include "fake_i2c.h"
#include "graph/iosched.h"
#include "graph/runtime.h"
#include "graph_env.h"
#include "hal_host.h"
#include "services/i2cbus.h"
#include "test_env.h"
#include "unity.h"

#define HEAD "{'caznic':1,'id':'t','name':'T',"

static const char kTn[] =
  "{'driver':1,'id':'tn','version':'1.0.0','name':'TN','summary':'Test device','category':'sensor',"
  "'i2c':{'addr':['0x44','0x46'],'speed':100000},"
  "'params':[{'id':'level','name':'L','type':'num','default':1,'live':true},{'id':'mode','name':'M','type':'num','default':0}],"
  "'inputs':[{'id':'set','name':'Set','type':'num','default':0}],'safe':{'set':7},"
  "'outputs':[{'id':'val','name':'V','type':'num'}],"
  "'init':[{'w':'01 {mode}'},{'w':'00','r':1,'to':'id'},{'check':'u8(id,0) == 0x5A','else':'wrong id'}],"
  "'poll':{'every_ms':20,'ops':[{'w':'10','r':1,'to':'d'},{'set':{'val':'u8(d,0)'}}]},"
  "'write':{'min_ms':50,'ops':[{'w':'20 {set} {level}'}]},"
  "'deinit':[{'w':'30 01'}]}";

static fake_regs_t s_dev, s_dev2;
static uint64_t    s_nextTickUs;

static void install( const char * t_json ) {

  char *        text = graphEnvJson( t_json );
  drv_install_t res;
  problem_t     items[4];
  problems_t    p;
  problemsInit( &p, items, 4 );
  err_t err = drvRegistryInstall( text, strlen( text ), false, &res, &p );
  memFree( text );
  TEST_ASSERT_EQUAL_MESSAGE( ERR_OK, err, p.count ? items[0].msg : "?" );
}

void setUp( void ) {

  graphEnvSetUp();
  halHostBoard()->rails[RAIL_3V3_EXT] = true;
  fakeI2cReset();
  i2cbusInit();
  ioschedReset();
  drvRegistryInit();
  memset( &s_dev, 0, sizeof s_dev );
  memset( &s_dev2, 0, sizeof s_dev2 );
  s_dev.regs[0x00] = 0x5A;
  s_dev.regs[0x10] = 42;
  s_dev2.regs[0x00] = 0x5A;
  TEST_ASSERT_TRUE( fakeI2cAdd( -1, 0x44, fakeRegsXfer, &s_dev ) );
  install( kTn );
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

static void test_start_poll_and_publish( void ) {

  load( HEAD "'nodes':[{'id':'s','type':'drv:tn','params':{'mode':3}}],'links':[]}" );
  TEST_ASSERT_EQUAL_UINT8( NODE_INIT, node( "s" )->status );
  GRAPH_EXPECT( "s.val", "null" );
  runMs( 100 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "s" )->status );
  TEST_ASSERT_EQUAL_HEX8( 3, s_dev.regs[0x01] );  // init ran with the parameter
  GRAPH_EXPECT( "s.val", "42" );
  s_dev.regs[0x10] = 43;
  runMs( 40 );
  GRAPH_EXPECT( "s.val", "43" );
  TEST_ASSERT_UINT16_WITHIN( 2, 20, node( "s" )->periodMs );
  TEST_ASSERT_EQUAL_UINT32( 100000, halHostBoard()->i2cSpeed );  // lowered to the driver's maximum
  // after start the write sequence ran once with the current input and parameters
  TEST_ASSERT_EQUAL_HEX8( 0, s_dev.regs[0x20] );
  TEST_ASSERT_EQUAL_HEX8( 1, s_dev.regs[0x21] );
}

// A colour output beyond 24 bits is no colour: the output becomes invalid (a cast of such a float is undefined).
static void test_colour_output_out_of_range( void ) {

  install( "{'driver':1,'id':'tc','version':'1.0.0','name':'TC','summary':'S','category':'sensor','i2c':{'addr':['0x44']},"
           "'outputs':[{'id':'c','name':'C','type':'color'}],'init':[],'poll':{'every_ms':20,'ops':[{'w':'10','r':1,'to':'d'},"
           "{'set':{'c':'u8(d,0) == 1 ? -1 : u8(d,0) == 2 ? 16777216 * 16777216 * 16777216 : 0xFF5A00'}}]}}" );
  load( HEAD "'nodes':[{'id':'s','type':'drv:tc'}],'links':[]}" );
  runMs( 100 );
  GRAPH_EXPECT( "s.c", "'#FF5A00'" );
  s_dev.regs[0x10] = 1;
  runMs( 40 );
  GRAPH_EXPECT( "s.c", "null" );
  s_dev.regs[0x10] = 2;
  runMs( 40 );
  GRAPH_EXPECT( "s.c", "null" );
}

static void test_inputs_reach_the_device_rate_limited( void ) {

  load( HEAD "'nodes':[{'id':'s','type':'drv:tn'}],'links':[]}" );
  runMs( 100 );
  uint32_t writesBefore = s_dev.writes;
  graphEnvSet( "s.set", "5" );
  runMs( 10 );
  TEST_ASSERT_EQUAL_HEX8( 5, s_dev.regs[0x20] );
  graphEnvSet( "s.set", "6" );
  runMs( 20 );
  TEST_ASSERT_EQUAL_HEX8( 5, s_dev.regs[0x20] );  // within min_ms of the last write
  runMs( 50 );
  TEST_ASSERT_EQUAL_HEX8( 6, s_dev.regs[0x20] );
  TEST_ASSERT_EQUAL_UINT32( writesBefore + 4, s_dev.writes );  // two write runs of 2 data bytes
  // an invalid input uses the driver's safe value
  graphEnvSet( "s.set", "null" );
  runMs( 60 );
  TEST_ASSERT_EQUAL_HEX8( 7, s_dev.regs[0x20] );
}

static void test_missing_after_three_failed_polls_and_back( void ) {

  load( HEAD "'nodes':[{'id':'s','type':'drv:tn'}],'links':[]}" );
  runMs( 60 );
  GRAPH_EXPECT( "s.val", "42" );
  fakeI2cSetPresent( -1, 0x44, false );
  runMs( 25 );  // the failed poll and the check probe 10 ms later: last value kept
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "s" )->status );
  GRAPH_EXPECT( "s.val", "42" );
  runMs( 50 );
  TEST_ASSERT_EQUAL_UINT8( NODE_MISSING, node( "s" )->status );
  TEST_ASSERT_TRUE( node( "s" )->hasErr );
  TEST_ASSERT_EQUAL_STRING( "nack", node( "s" )->err.code );
  TEST_ASSERT_EQUAL_STRING( "probe", node( "s" )->err.seq );  // after the failed poll only probes run
  TEST_ASSERT_EQUAL_STRING( "no answer from 0x44", node( "s" )->err.msg );
  GRAPH_EXPECT( "s.val", "null" );
  // re-probed every second; init runs again when it answers
  s_dev.regs[0x01] = 0xEE;
  runMs( 2000 );
  TEST_ASSERT_EQUAL_UINT8( NODE_MISSING, node( "s" )->status );
  fakeI2cSetPresent( -1, 0x44, true );
  runMs( 1100 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "s" )->status );
  TEST_ASSERT_FALSE( node( "s" )->hasErr );
  TEST_ASSERT_EQUAL_HEX8( 0, s_dev.regs[0x01] );
  GRAPH_EXPECT( "s.val", "42" );
}

static void test_start_failures( void ) {

  // nobody at the address: missing, retried every second
  load( HEAD "'nodes':[{'id':'s','type':'drv:tn','params':{'addr':'0x46'}}],'links':[]}" );
  runMs( 50 );
  TEST_ASSERT_EQUAL_UINT8( NODE_MISSING, node( "s" )->status );
  TEST_ASSERT_EQUAL_STRING( "init", node( "s" )->err.seq );
  TEST_ASSERT_EQUAL_STRING( "init/0", node( "s" )->err.op );
  // a device that answers but fails the check: error, retried every 5 s
  TEST_ASSERT_TRUE( fakeI2cAdd( -1, 0x46, fakeRegsXfer, &s_dev2 ) );
  s_dev2.regs[0x00] = 0x11;
  runMs( 1100 );
  TEST_ASSERT_EQUAL_UINT8( NODE_ERROR, node( "s" )->status );
  TEST_ASSERT_EQUAL_STRING( "check", node( "s" )->err.code );
  TEST_ASSERT_EQUAL_STRING( "wrong id", node( "s" )->err.msg );
  s_dev2.regs[0x00] = 0x5A;
  runMs( 3000 );
  TEST_ASSERT_EQUAL_UINT8( NODE_ERROR, node( "s" )->status );
  runMs( 2200 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "s" )->status );
}

static void test_live_parameter_writes_other_parameter_restarts( void ) {

  load( HEAD "'nodes':[{'id':'s','type':'drv:tn'}],'links':[]}" );
  runMs( 100 );
  uint32_t   gen = 0;
  problem_t  items[4];
  problems_t p;
  problemsInit( &p, items, 4 );
  cJSON * v = cJSON_CreateNumber( 9 );
  TEST_ASSERT_EQUAL( ERR_OK, runtimeParam( "s", "level", v, &p, &gen ) );
  runMs( 60 );
  TEST_ASSERT_EQUAL_HEX8( 9, s_dev.regs[0x21] );
  TEST_ASSERT_EQUAL_HEX8( 0, s_dev.regs[0x01] );
  cJSON_SetNumberValue( v, 4 );
  TEST_ASSERT_EQUAL( ERR_OK, runtimeParam( "s", "mode", v, &p, &gen ) );
  runMs( 60 );
  TEST_ASSERT_EQUAL_HEX8( 4, s_dev.regs[0x01] );  // init ran again
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "s" )->status );
  cJSON_Delete( v );
}

static void test_swaps_stop_removed_nodes_and_carry_kept_ones( void ) {

  load( HEAD "'nodes':[{'id':'s','type':'drv:tn'},{'id':'c','type':'const_num','params':{'value':1}}],'links':[]}" );
  runMs( 100 );
  s_dev.regs[0x01] = 0xEE;
  // same node, an unrelated change: state carried, no deinit, no second init
  load( HEAD "'nodes':[{'id':'s','type':'drv:tn'},{'id':'c','type':'const_num','params':{'value':2}}],'links':[]}" );
  runMs( 100 );
  TEST_ASSERT_EQUAL_HEX8( 0xEE, s_dev.regs[0x01] );
  TEST_ASSERT_EQUAL_HEX8( 0, s_dev.regs[0x30] );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "s" )->status );
  GRAPH_EXPECT( "s.val", "42" );
  // address changed (a structural parameter): the old node is stopped, a new one starts at the new address
  TEST_ASSERT_TRUE( fakeI2cAdd( -1, 0x46, fakeRegsXfer, &s_dev2 ) );
  s_dev2.regs[0x10] = 77;
  load( HEAD "'nodes':[{'id':'s','type':'drv:tn','params':{'addr':'0x46'}}],'links':[]}" );
  runMs( 100 );
  TEST_ASSERT_EQUAL_HEX8( 1, s_dev.regs[0x30] );  // deinit at 0x44
  GRAPH_EXPECT( "s.val", "77" );
  // removed: deinit, and the old graph is freed only after the io task ran the stop hook
  load( HEAD "'nodes':[],'links':[]}" );
  TEST_ASSERT_EQUAL_HEX8( 0, s_dev2.regs[0x30] );
  runMs( 30 );
  TEST_ASSERT_EQUAL_HEX8( 1, s_dev2.regs[0x30] );
  TEST_ASSERT_FALSE( runtimeSwapPending() );
}

static void test_retired_graph_waits_for_io_stop( void ) {

  load( HEAD "'nodes':[{'id':'s','type':'drv:tn'}],'links':[]}" );
  runMs( 50 );
  graphEnvLoad( HEAD "'nodes':[],'links':[]}" );  // swapped in, io not run yet
  TEST_ASSERT_EQUAL( ERR_OK, graphEnvTryLoad( HEAD "'nodes':[{'id':'x','type':'const_num'}],'links':[]}" ) );
  graphEnvTicks( 3 );
  TEST_ASSERT_TRUE( runtimeSwapPending() );  // the previous swap is not collected before the stop hook ran
  ioschedStep();
  graphEnvTicks( 2 );  // collected after the first, swapped in by the second
  TEST_ASSERT_FALSE( runtimeSwapPending() );
  TEST_ASSERT_EQUAL_HEX8( 1, s_dev.regs[0x30] );
}

static void test_display_flushes_only_changes( void ) {

  static fake_regs_t oled;
  memset( &oled, 0, sizeof oled );
  TEST_ASSERT_EQUAL_INT( 0, drvRegistryLoadBundled( g_embeddedDrivers, g_embeddedDriverCount, NULL ) );
  TEST_ASSERT_TRUE( fakeI2cAdd( -1, 0x3C, fakeRegsXfer, &oled ) );
  load( HEAD "'nodes':[{'id':'d','type':'drv:ssd1306_128x32'}],'links':[]}" );
  graphEnvSet( "d.line1", "'Hello'" );
  runMs( 50 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "d" )->status );
  uint32_t n = fakeI2cXfers();
  TEST_ASSERT_TRUE( n >= 3 + 1 + 16 );  // init (3), window, 512 bytes in 16 chunks
  runMs( 500 );
  TEST_ASSERT_EQUAL_UINT32( n + 1, fakeI2cXfers() );  // unchanged: only the presence probe
  TEST_ASSERT_EQUAL_UINT8( 0, fakeI2cLogAt( fakeI2cLogCount() - 1 )->wn );
  graphEnvSet( "d.line1", "'World'" );
  graphEnvSet( "d.line2", "'x'" );
  runMs( 300 );
  TEST_ASSERT_EQUAL_UINT32( n + 1 + 17, fakeI2cXfers() );  // one flush (max 10 per second, both changes in one)
  // the live brightness parameter (contrast, in %) runs the write sequence: 20 % is 51 of 255
  uint32_t   gen = 0;
  problem_t  items[4];
  problems_t p;
  problemsInit( &p, items, 4 );
  cJSON * v = cJSON_CreateNumber( 20 );
  TEST_ASSERT_EQUAL( ERR_OK, runtimeParam( "d", "contrast", v, &p, &gen ) );
  cJSON_Delete( v );
  runMs( 200 );
  const fake_xfer_t * last = fakeI2cLogAt( fakeI2cLogCount() - 1 );
  TEST_ASSERT_EQUAL_HEX8( 0x81, last->w[1] );
  TEST_ASSERT_EQUAL_HEX8( 0x33, last->w[2] );
}

// The screen chosen by Show screen, its slots, labels and icon; a screen that is not used shows Screen 1; Trend keeps
// a sample every 0.47 s.
static void test_display_shows_the_chosen_screen( void ) {

  TEST_ASSERT_EQUAL_INT( 0, drvRegistryLoadBundled( g_embeddedDrivers, g_embeddedDriverCount, NULL ) );
  load( HEAD "'nodes':[{'id':'d','type':'drv:ssd1306_128x64','params':{'screen1':'big','labels1':'Speed',"
             "'screen2':'two','labels2':'A, B','screen3':'trend'}}],'links':[]}" );
  static scr_view_t v;
  graphEnvSet( "d.line1", "'42 %'" );
  graphEnvSet( "d.s2_1", "'1'" );
  graphEnvSet( "d.s2_2", "'2'" );
  runMs( 30 );
  TEST_ASSERT_TRUE( drvNodeView( node( "d" ), &v ) );
  TEST_ASSERT_EQUAL_UINT8( SCR_BIG, v.screen.type );
  TEST_ASSERT_EQUAL_STRING( "42 %", v.screen.slots[0] );
  TEST_ASSERT_EQUAL_STRING( "Speed", v.screen.labels );
  TEST_ASSERT_TRUE( isnan( v.screen.bar ) );
  graphEnvSet( "d.show", "2" );
  runMs( 20 );
  drvNodeView( node( "d" ), &v );
  TEST_ASSERT_EQUAL_UINT8( SCR_TWO, v.screen.type );
  TEST_ASSERT_EQUAL_STRING( "2", v.screen.slots[1] );
  TEST_ASSERT_EQUAL_STRING( "A, B", v.screen.labels );
  graphEnvSet( "d.show", "4" );  // not used
  runMs( 20 );
  drvNodeView( node( "d" ), &v );
  TEST_ASSERT_EQUAL_UINT8( SCR_BIG, v.screen.type );
  graphEnvSet( "d.show", "3" );
  graphEnvSet( "d.s3_1", "'21.456 \x7F" "C'" );
  runMs( 2000 );
  drvNodeView( node( "d" ), &v );
  TEST_ASSERT_EQUAL_UINT8( SCR_TREND, v.screen.type );
  TEST_ASSERT_TRUE( v.screen.trendCount >= 4 && v.screen.trendCount <= 5 );
  TEST_ASSERT_EQUAL_FLOAT( 21.46f, v.screen.trend[v.screen.trendCount - 1] );
  graphEnvSet( "d.on", "false" );
  runMs( 20 );
  drvNodeView( node( "d" ), &v );
  TEST_ASSERT_FALSE( v.on );
}

static void test_multiplexer_channel( void ) {

  fakeI2cRemove( -1, 0x44 );
  fakeI2cSetMux( 0x71 );
  TEST_ASSERT_TRUE( fakeI2cAdd( 2, 0x44, fakeRegsXfer, &s_dev ) );
  load( HEAD "'i2c':{'mux':'0x71','speed':50000},'nodes':[{'id':'s','type':'drv:tn','params':{'mux_ch':2}}],'links':[]}" );
  runMs( 100 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "s" )->status );
  GRAPH_EXPECT( "s.val", "42" );
  TEST_ASSERT_EQUAL_INT( 0x71, i2cbusMux() );
  TEST_ASSERT_EQUAL_UINT32( 50000, halHostBoard()->i2cSpeed );
}

// A configuration whose bus is slower than a driver needs for its time budgets gets an `i2c_speed` warning: by its own
// clock setting or because a slow device lowers the whole bus.
static void test_bus_speed_warning( void ) {

  TEST_ASSERT_EQUAL_INT( 0, drvRegistryLoadBundled( g_embeddedDrivers, g_embeddedDriverCount, NULL ) );
  const char * oled = "'nodes':[{'id':'d','type':'drv:ssd1306_128x64'}],'links':[]}";
  char         json[400];
  snprintf( json, sizeof json, HEAD "'i2c':{'speed':400000},%s", oled );
  TEST_ASSERT_FALSE( problemsHasRule( graphEnvValidate( json ), "i2c_speed" ) );
  snprintf( json, sizeof json, HEAD "'i2c':{'speed':100000},%s", oled );
  TEST_ASSERT_TRUE( problemsHasRule( graphEnvValidate( json ), "i2c_speed" ) );
  snprintf( json, sizeof json, HEAD "'nodes':[{'id':'d','type':'drv:ssd1306_128x64'},{'id':'io','type':'drv:pcf8574'}],"
                                    "'links':[]}" );
  const problems_t * p = graphEnvValidate( json );
  TEST_ASSERT_TRUE( problemsHasRule( p, "i2c_speed" ) );  // the PCF8574 (100 kHz) slows the bus for the display
  TEST_ASSERT_EQUAL_UINT16( 0, p->errors );
}

// The first transaction after t_from that carries data (probes have none).
static const fake_xfer_t * firstData( size_t t_from ) {

  for ( size_t k = t_from; k < fakeI2cLogCount(); ++k ) {

    if ( fakeI2cLogAt( k )->wn || fakeI2cLogAt( k )->rn ) {

      return fakeI2cLogAt( k );
    }
  }
  return NULL;
}

static void test_single_glitch_does_not_run_init_again( void ) {

  load( HEAD "'nodes':[{'id':'s','type':'drv:tn','params':{'mode':3}}],'links':[]}" );
  runMs( 60 );
  s_dev.regs[0x01] = 0xEE;  // state the device keeps (an encoder's position, say); init would overwrite it
  fakeI2cFailNext( 0x44, ERR_NACK );
  fakeI2cLogClear();
  runMs( 100 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "s" )->status );
  TEST_ASSERT_EQUAL_HEX8( 0xEE, s_dev.regs[0x01] );  // the probe answered: no init
  for ( size_t k = 0; k < fakeI2cLogCount(); ++k ) {

    const fake_xfer_t * x = fakeI2cLogAt( k );
    TEST_ASSERT_FALSE_MESSAGE( x->wn && 0x01 == x->w[0], "init ran again" );
  }
  s_dev.regs[0x10] = 43;
  runMs( 40 );
  GRAPH_EXPECT( "s.val", "43" );  // polls go on
}

static void test_quick_replug_runs_init_again( void ) {

  load( HEAD "'nodes':[{'id':'s','type':'drv:tn','params':{'mode':3}}],'links':[]}" );
  runMs( 60 );
  TEST_ASSERT_EQUAL_HEX8( 3, s_dev.regs[0x01] );
  // a loose cable: gone until the check probe has failed as well, then back with power-on register values
  fakeI2cSetPresent( -1, 0x44, false );
  for ( int k = 0; k < 40 && !node( "s" )->ioReinit; ++k ) {

    runMs( 1 );
  }
  TEST_ASSERT_TRUE( node( "s" )->ioReinit );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "s" )->status );
  s_dev.regs[0x01] = 0;
  fakeI2cSetPresent( -1, 0x44, true );
  fakeI2cLogClear();
  runMs( 60 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "s" )->status );
  TEST_ASSERT_EQUAL_HEX8( 3, s_dev.regs[0x01] );  // init ran again
  const fake_xfer_t * first = firstData( 0 );
  TEST_ASSERT_NOT_NULL( first );
  TEST_ASSERT_EQUAL_HEX8( 0x01, first->w[0] );  // before any poll
  GRAPH_EXPECT( "s.val", "42" );
}

static void test_unplugged_display_is_noticed_and_comes_back( void ) {

  static fake_regs_t oled;
  memset( &oled, 0, sizeof oled );
  TEST_ASSERT_EQUAL_INT( 0, drvRegistryLoadBundled( g_embeddedDrivers, g_embeddedDriverCount, NULL ) );
  TEST_ASSERT_TRUE( fakeI2cAdd( -1, 0x3C, fakeRegsXfer, &oled ) );
  load( HEAD "'nodes':[{'id':'d','type':'drv:ssd1306_128x32'}],'links':[]}" );
  graphEnvSet( "d.line1", "'Hello'" );
  runMs( 100 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "d" )->status );
  // nothing to draw, but the idle probe notices the unplug: it fails, the check probe 10 ms later too, and the
  // re-check 0.5 s after that, so the display is missing within about a second
  fakeI2cSetPresent( -1, 0x3C, false );
  runMs( 400 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "d" )->status );
  runMs( 700 );
  TEST_ASSERT_EQUAL_UINT8( NODE_MISSING, node( "d" )->status );
  TEST_ASSERT_EQUAL_STRING( "no answer from 0x3C", node( "d" )->err.msg );
  // replugged: init and a full flush of the current content within the 1 s retry
  memset( &oled, 0, sizeof oled );
  fakeI2cSetPresent( -1, 0x3C, true );
  fakeI2cLogClear();
  runMs( 1100 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "d" )->status );
  TEST_ASSERT_TRUE( oled.writes > 512 );  // init commands and the whole framebuffer
}

static void test_multiplexer_replug_and_power_cycle( void ) {

  fakeI2cRemove( -1, 0x44 );
  fakeI2cSetMux( 0x70 );
  TEST_ASSERT_TRUE( fakeI2cAdd( 1, 0x44, fakeRegsXfer, &s_dev ) );
  load( HEAD "'i2c':{'mux':'0x70'},'nodes':[{'id':'s','type':'drv:tn','params':{'mux_ch':1}}],'links':[]}" );
  runMs( 60 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "s" )->status );
  // the multiplexer loses power (all channels off): the next transaction selects the channel again
  fakeI2cSetMux( 0x70 );
  uint32_t errors = i2cbusErrors();
  runMs( 100 );
  TEST_ASSERT_EQUAL_UINT32( errors, i2cbusErrors() );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "s" )->status );
  // the sensor behind channel 1 is unplugged and plugged back
  fakeI2cSetPresent( 1, 0x44, false );
  runMs( 200 );
  TEST_ASSERT_EQUAL_UINT8( NODE_MISSING, node( "s" )->status );
  s_dev.regs[0x01] = 0xEE;
  fakeI2cSetPresent( 1, 0x44, true );
  runMs( 1100 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "s" )->status );
  TEST_ASSERT_EQUAL_HEX8( 0, s_dev.regs[0x01] );
  GRAPH_EXPECT( "s.val", "42" );
}

static void test_stuck_bus_is_recovered( void ) {

  load( HEAD "'nodes':[{'id':'s','type':'drv:tn'}],'links':[]}" );
  runMs( 1100 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "s" )->status );
  halHostBoard()->i2cSdaStuck = true;  // a device cut off mid-byte holds SDA low
  runMs( 100 );
  TEST_ASSERT_FALSE( halHostBoard()->i2cSdaStuck );
  TEST_ASSERT_EQUAL_UINT32( 1, i2cbusRecoveries() );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "s" )->status );
  GRAPH_EXPECT( "s.val", "42" );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_start_poll_and_publish );
  RUN_TEST( test_colour_output_out_of_range );
  RUN_TEST( test_inputs_reach_the_device_rate_limited );
  RUN_TEST( test_missing_after_three_failed_polls_and_back );
  RUN_TEST( test_start_failures );
  RUN_TEST( test_live_parameter_writes_other_parameter_restarts );
  RUN_TEST( test_swaps_stop_removed_nodes_and_carry_kept_ones );
  RUN_TEST( test_retired_graph_waits_for_io_stop );
  RUN_TEST( test_display_flushes_only_changes );
  RUN_TEST( test_display_shows_the_chosen_screen );
  RUN_TEST( test_multiplexer_channel );
  RUN_TEST( test_bus_speed_warning );
  RUN_TEST( test_single_glitch_does_not_run_init_again );
  RUN_TEST( test_quick_replug_runs_init_again );
  RUN_TEST( test_unplugged_display_is_noticed_and_comes_back );
  RUN_TEST( test_multiplexer_replug_and_power_cycle );
  RUN_TEST( test_stuck_bus_is_recovered );
  return UNITY_END();
}
