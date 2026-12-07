// test_actuator.c – Driver actuators (proposal §2.5): the loader's rules for the "actuator" block, test vectors that
// prove the safe bytes before an install, and the hold in the io scheduler: STOP, an unarmed preview, a preview the
// app left, the device menu, sleep and a removed node send the safe bytes once; then only reads go on (a poll that
// would send ends them, and its outputs turn invalid); the release starts the node again.
#include <string.h>

#include "base/json.h"
#include "base/mem.h"
#include "driver/drv_load.h"
#include "driver/drv_registry.h"
#include "driver/drv_vectors.h"
#include "embedded_assets.h"
#include "fake_i2c.h"
#include "fake_j40.h"
#include "graph/iosched.h"
#include "graph/runtime.h"
#include "graph_env.h"
#include "hal_host.h"
#include "services/i2cbus.h"
#include "services/safety.h"
#include "services/spibus.h"
#include "services/uartport.h"
#include "test_env.h"
#include "unity.h"

#define HEAD "{'caznic':1,'id':'t','name':'T',"

// A flap on I2C 0x40: init wakes it, write sets the position, the poll reads where it is (a write-read), deinit puts
// it to sleep, the safe bytes switch it off.
#define ACT_HEAD                                                                                                     \
  "{'driver':1,'requires':2,'id':'act','version':'1.0.0','name':'Flap','summary':'Test actuator','category':'actuator',"         \
  "'i2c':{'addr':['0x40']},'params':[{'id':'off','name':'Off','type':'num','default':16}],"                       \
  "'inputs':[{'id':'pos','name':'Pos','type':'num','default':5}],'outputs':[{'id':'at','name':'At','type':'num'}]," \
  "'init':[{'w':'00 20'}],'write':{'min_ms':0,'ops':[{'w':'06 {pos}'}]},'deinit':[{'w':'00 10'}],"                \
  "'poll':{'every_ms':20,'ops':[{'w':'07','r':1,'to':'p'},{'set':{'at':'u8(p,0)'}}]},"

static const char kAct[] = ACT_HEAD "'actuator':{'moves':'the flap','safe':['FD {off}']},"
                                    "'tests':[{'name':'t','init':['w 00 20'],'write':['w 06 05'],'safe':['w FD 10']}]}";

static fake_regs_t s_dev;
static uint64_t    s_nextTickUs;

static err_t load( const char * t_json, drv_model_t ** t_m, problems_t * t_p ) {

  char * text = graphEnvJson( t_json );
  err_t  err  = drvLoad( text, strlen( text ), true, t_m, t_p );
  memFree( text );
  return err;
}

static err_t install( const char * t_json, problems_t * t_p ) {

  char *        text = graphEnvJson( t_json );
  drv_install_t res;
  err_t         err = drvRegistryInstall( text, strlen( text ), true, &res, t_p );
  memFree( text );
  return err;
}

void setUp( void ) {

  graphEnvSetUp();
  halHostBoard()->rails[RAIL_3V3_EXT] = true;
  fakeI2cReset();
  i2cbusInit();
  spibusInit();
  uartportInit();
  ioschedReset();
  drvRegistryInit();
  safetyInit();
  safetyBootDone();
  memset( &s_dev, 0, sizeof s_dev );
  TEST_ASSERT_TRUE( fakeI2cAdd( -1, 0x40, fakeRegsXfer, &s_dev ) );
  s_nextTickUs = halNowUs();
}

void tearDown( void ) {

  halHostSetI2c( NULL );
  graphEnvTearDown();
  drvRegistryInit();
  safetyInit();
}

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

// Writes to 0x40 since the last fakeI2cLogClear, as "w 00 20; w FD 10" (reads and probes left out).
static const char * logText( void ) {

  static char out[256];
  out[0] = 0;
  for ( size_t k = 0; k < fakeI2cLogCount(); ++k ) {

    const fake_xfer_t * x = fakeI2cLogAt( k );
    if ( 0x40 != x->addr || !x->wn || x->rn ) {

      continue;
    }
    size_t n = strlen( out );
    snprintf( out + n, sizeof out - n, "%sw", n ? "; " : "" );
    for ( uint8_t b = 0; b < x->wn && b < sizeof x->w; ++b ) {

      n = strlen( out );
      snprintf( out + n, sizeof out - n, " %02X", x->w[b] );
    }
  }
  return out;
}

static void start( void ) {

  problem_t  items[4];
  problems_t p;
  problemsInit( &p, items, 4 );
  TEST_ASSERT_EQUAL_MESSAGE( ERR_OK, install( kAct, &p ), p.count ? items[0].msg : "?" );
  graphEnvLoad( HEAD "'nodes':[{'id':'a','type':'drv:act'}],'links':[]}" );
  s_nextTickUs = halNowUs() + 10000;
  runMs( 100 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "a" )->status );
  TEST_ASSERT_EQUAL_HEX8( 0x20, s_dev.regs[0x00] );
  TEST_ASSERT_EQUAL_HEX8( 5, s_dev.regs[0x06] );
}

// ---------------------------------------------------------------- loader

static void expectProblem( const char * t_json, const char * t_part ) {

  problem_t     items[8];
  problems_t    p;
  drv_model_t * m = NULL;
  problemsInit( &p, items, 8 );
  TEST_ASSERT_EQUAL( ERR_INVALID_DRIVER, load( t_json, &m, &p ) );
  bool found = false;
  for ( int k = 0; k < p.count && k < 8; ++k ) {

    found = found || strstr( items[k].msg, t_part );
  }
  TEST_ASSERT_TRUE_MESSAGE( found, p.count ? items[0].msg : t_part );
}

static void test_loader_reads_the_actuator_block( void ) {

  drv_model_t * m = NULL;
  TEST_ASSERT_EQUAL( ERR_OK, load( kAct, &m, NULL ) );
  TEST_ASSERT_TRUE( m->actuator );
  TEST_ASSERT_EQUAL_STRING( "the flap", drvStr( m, m->moves ) );
  TEST_ASSERT_EQUAL_UINT8( 1, m->safeCount );
  TEST_ASSERT_FALSE( m->commands );  // I2C: the address is all it reaches
  char * d = jsonPrint( m->descriptor );
  TEST_ASSERT_NOT_NULL( strstr( d, "\"actuator\":{\"moves\":\"the flap\"}" ) );
  memFree( d );
  drvModelFree( m );
}

static void test_loader_rules( void ) {

  expectProblem( ACT_HEAD "'actuator':{'moves':'the flap','safe':['FD 10']},'tests':[{'name':'t','write':['w 06 05']}]}",
                 "a test vector with a \"safe\" transcript" );
  expectProblem( ACT_HEAD "'tests':[]}", "needs an \"actuator\" block" );
  expectProblem( ACT_HEAD "'actuator':{'moves':'the flap','safe':['FD {pos}']},'tests':[{'name':'t','safe':['w FD 05']}]}",
                 "parameters only" );
  expectProblem( ACT_HEAD "'actuator':{'moves':'the flap','safe':[]},'tests':[{'name':'t','safe':[]}]}", "lists 1 to 4" );
  expectProblem( ACT_HEAD "'actuator':{'moves':'x','safe':['FD 10']},'tests':[{'name':'t','safe':['w FD 10']}]}",
                 "names what it moves" );
  expectProblem( ACT_HEAD "'actuator':{'moves':'the flap','safe':['{crc:modbus} FD']},'tests':[{'name':'t','safe':['w FD']}]}",
                 "put it after them" );
  expectProblem( "{'driver':1,'requires':2,'id':'act','version':'1.0.0','name':'F','summary':'S','category':'io','i2c':{'addr':['0x40']},"
                 "'init':[{'w':'00'}],'actuator':{'moves':'the flap','safe':['FD 10']},'tests':[{'name':'t','safe':['w FD 10']}]}",
                 "\"write\" sequence, which is missing" );
}

// A level-1 firmware ignores the actuator block it does not know and would run the driver unheld: an actuator file
// says "requires": 2, which such a firmware refuses, and this one refuses a level above its own.
static void test_an_actuator_requires_level_2( void ) {

  static const char kReq[] = "'requires':2,";
  const char *      at     = strstr( kAct, kReq );
  TEST_ASSERT_NOT_NULL( at );
  char   json[sizeof kAct];
  size_t head = (size_t)( at - kAct );
  memcpy( json, kAct, head );
  strcpy( json + head, at + strlen( kReq ) );
  expectProblem( json, "an actuator driver says \"requires\": 2" );
  memcpy( json, kAct, sizeof kAct );
  json[head + strlen( kReq ) - 2] = '3';
  expectProblem( json, "needs interpreter level 3, this firmware has 2" );
}

static void test_crc_modbus_in_templates( void ) {

  drv_model_t * m = NULL;
  problem_t     items[4];
  problems_t    p;
  problemsInit( &p, items, 4 );
  // 01 03 00 00 00 01 has the Modbus CRC 84 0A (low byte first)
  TEST_ASSERT_EQUAL_MESSAGE( ERR_OK, load( ACT_HEAD "'actuator':{'moves':'the flap','safe':['01 03 00 00 00 01 {crc:modbus}']},"
                                                    "'tests':[{'name':'t','safe':['w 01 03 00 00 00 01 84 0A']}]}", &m, &p ),
                             p.count ? items[0].msg : "?" );
  drv_vector_result_t res;
  TEST_ASSERT_EQUAL_INT( -1, drvVectorsFirstFailure( m, &res ) );
  drvModelFree( m );
}

// ---------------------------------------------------------------- install

static void test_install_proves_the_safe_bytes( void ) {

  problem_t  items[4];
  problems_t p;
  problemsInit( &p, items, 4 );
  TEST_ASSERT_EQUAL( ERR_INVALID_DRIVER,
                     install( ACT_HEAD "'actuator':{'moves':'the flap','safe':['FD {off}']},"
                                       "'tests':[{'name':'wrong','write':['w 06 05'],'safe':['w FD 00']}]}", &p ) );
  TEST_ASSERT_EQUAL_INT( 1, p.count );
  TEST_ASSERT_NOT_NULL_MESSAGE( strstr( items[0].msg, "Test \"wrong\" fails: safe:" ), items[0].msg );
  TEST_ASSERT_EQUAL_STRING( "/tests/0", items[0].path );
  TEST_ASSERT_NULL( drvRegistryFind( "act" ) );
  problemsClear( &p );
  TEST_ASSERT_EQUAL( ERR_OK, install( kAct, &p ) );
  TEST_ASSERT_NULL( drvRegistryModel( "act" )->tests );  // the tests are not kept
}

// ---------------------------------------------------------------- hold

static void test_stop_holds_and_reset_starts_again( void ) {

  start();
  fakeI2cLogClear();
  safetyStop();
  runMs( 20 );
  TEST_ASSERT_EQUAL_UINT8( NODE_DISARMED, node( "a" )->status );
  TEST_ASSERT_FALSE( node( "a" )->hasErr );            // held is no error (M23 §2.10 keeps it so for code blocks)
  TEST_ASSERT_EQUAL_UINT8( IO_BUSY_NONE, node( "a" )->ioBusy );  // declarative hooks never wait
  TEST_ASSERT_EQUAL_STRING( "w FD 10", logText() );  // the safe bytes, once
  fakeI2cLogClear();
  runMs( 1500 );  // no write, poll or probe while held
  TEST_ASSERT_EQUAL_STRING( "", logText() );
  TEST_ASSERT_TRUE( ioschedActuatorsHeld() );
  s_dev.regs[0x00] = 0;
  TEST_ASSERT_EQUAL( ERR_OK, safetyReset() );
  runMs( 50 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "a" )->status );
  TEST_ASSERT_EQUAL_STRING( "w 00 20; w 06 05", logText() );  // init again, then the current inputs
  TEST_ASSERT_FALSE( ioschedActuatorsHeld() );
}

static void test_preview_holds_until_armed_and_while_the_app_is_gone( void ) {

  start();
  safetySetLinked( true );
  safetySetPreview( true );
  runMs( 20 );
  TEST_ASSERT_EQUAL_UINT8( NODE_DISARMED, node( "a" )->status );
  safetyArm( true );
  runMs( 50 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "a" )->status );
  fakeI2cLogClear();
  safetySetLinked( false );  // the app left: held until it comes back or the preview is dropped
  runMs( 20 );
  TEST_ASSERT_EQUAL_UINT8( NODE_DISARMED, node( "a" )->status );
  TEST_ASSERT_EQUAL_STRING( "w FD 10", logText() );
  safetySetLinked( true );
  runMs( 50 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "a" )->status );
  safetySetPreview( false );
}

static void test_menu_and_shutdown_hold( void ) {

  start();
  safetySetMenu( true );
  runMs( 20 );
  TEST_ASSERT_EQUAL_UINT8( NODE_DISARMED, node( "a" )->status );
  safetySetMenu( false );
  runMs( 50 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "a" )->status );
  TEST_ASSERT_FALSE( ioschedActuatorsHeld() );
  fakeI2cLogClear();
  safetySetShutdown( true );  // sleep or a reset is coming
  ioschedStep();
  TEST_ASSERT_TRUE( ioschedActuatorsHeld() );
  TEST_ASSERT_EQUAL_STRING( "w FD 10", logText() );
  safetySetShutdown( false );
}

static void test_removed_actuator_is_left_held( void ) {

  start();
  fakeI2cLogClear();
  graphEnvLoad( HEAD "'nodes':[],'links':[]}" );
  runMs( 20 );
  TEST_ASSERT_EQUAL_STRING( "w 00 10; w FD 10", logText() );  // deinit, then the safe bytes
  // a held actuator that leaves sends only its safe bytes
  graphEnvLoad( HEAD "'nodes':[{'id':'a','type':'drv:act'}],'links':[]}" );
  runMs( 50 );
  safetyStop();
  runMs( 20 );
  fakeI2cLogClear();
  graphEnvLoad( HEAD "'nodes':[],'links':[]}" );
  runMs( 20 );
  TEST_ASSERT_EQUAL_STRING( "w FD 10", logText() );
}

static void test_held_actuator_keeps_reading( void ) {

  start();
  s_dev.regs[0x07] = 3;
  runMs( 50 );
  GRAPH_EXPECT( "a.at", "3" );
  safetyStop();
  s_dev.regs[0x07] = 9;
  runMs( 50 );
  TEST_ASSERT_EQUAL_UINT8( NODE_DISARMED, node( "a" )->status );
  GRAPH_EXPECT( "a.at", "9" );  // a write-read is a read: the sensor value stays live
}

// The Modbus board's poll has to send a request, so a held board stops talking and its relay states turn invalid.
static void test_held_uart_actuator_goes_quiet( void ) {

  static fake_replay_t replay;
  drv_model_t *        m = NULL;
  const core_file_t *  f = NULL;
  for ( size_t k = 0; k < g_embeddedDriverCount; ++k ) {

    f = 0 == strcmp( g_embeddedDrivers[k].name, "modbus_relay4.json" ) ? &g_embeddedDrivers[k] : f;
  }
  TEST_ASSERT_NOT_NULL( f );
  TEST_ASSERT_EQUAL( ERR_OK, drvLoad( f->text, f->len, true, &m, NULL ) );
  TEST_ASSERT_EQUAL_INT( 0, drvRegistryLoadBundled( f, 1, NULL ) );
  fakeJ40Reset();
  fakeReplayInit( &replay, cJSON_GetArrayItem( m->tests, 0 ), -1 );
  fakeJ40SetUart( &replay );
  graphEnvLoad( HEAD "'nodes':[{'id':'r','type':'drv:modbus_relay4'}],'links':[]}" );
  s_nextTickUs = halNowUs() + 10000;
  runMs( 1300 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "r" )->status );
  GRAPH_EXPECT( "r.on1", "false" );
  safetyStop();
  runMs( 30 );
  size_t n = fakeJ40LogCount();
  const fake_j40_xfer_t * last = fakeJ40LogAt( n - 1 );
  TEST_ASSERT_TRUE( last->uart );
  TEST_ASSERT_EQUAL_size_t( 10, last->n );  // 01 0F 00 00 00 04 01 00 3E 96: all relays off
  TEST_ASSERT_EQUAL_HEX8( 0x00, last->b[7] );
  TEST_ASSERT_EQUAL_HEX8( 0x96, last->b[9] );
  TEST_ASSERT_EQUAL_UINT8( NODE_DISARMED, node( "r" )->status );
  GRAPH_EXPECT( "r.on1", "null" );
  uint32_t before = fakeJ40Xfers();
  runMs( 2500 );
  TEST_ASSERT_EQUAL_UINT32( before, fakeJ40Xfers() );  // its poll would send: nothing more while held
  graphEnvLoad( HEAD "'nodes':[],'links':[]}" );
  runMs( 20 );
  halHostSetUart( NULL );
  halHostSetSpi( NULL );
  drvModelFree( m );
}

static void test_no_actuator_means_nothing_to_wait_for( void ) {

  graphEnvLoad( HEAD "'nodes':[],'links':[]}" );
  safetySetShutdown( true );
  ioschedStep();
  TEST_ASSERT_TRUE( ioschedActuatorsHeld() );
  safetySetShutdown( false );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_loader_reads_the_actuator_block );
  RUN_TEST( test_loader_rules );
  RUN_TEST( test_an_actuator_requires_level_2 );
  RUN_TEST( test_crc_modbus_in_templates );
  RUN_TEST( test_install_proves_the_safe_bytes );
  RUN_TEST( test_stop_holds_and_reset_starts_again );
  RUN_TEST( test_preview_holds_until_armed_and_while_the_app_is_gone );
  RUN_TEST( test_menu_and_shutdown_hold );
  RUN_TEST( test_removed_actuator_is_left_held );
  RUN_TEST( test_held_actuator_keeps_reading );
  RUN_TEST( test_held_uart_actuator_goes_quiet );
  RUN_TEST( test_no_actuator_means_nothing_to_wait_for );
  return UNITY_END();
}
