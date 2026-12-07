// test_actuator_hold.c – The actuator hold where it meets a running sequence and the raw bus tools (M25 review R3):
// a hold that begins during a declarative actuator's init or write ends it at once and sends the safe bytes, also in
// drv.test; held, an I2C write-read writes one byte at most and SPI writes nothing; an SPI actuator's safe bytes go
// with D/C low; a start that fails part-way sends them too. On the whole simulated device: raw transfers do not send
// while STOP or a fault is latched, and releasing SPI leaves the RS-485 direction line of an open J40 UART alone.
#include <string.h>

#include "base/json.h"
#include "base/mem.h"
#include "driver/drv_load.h"
#include "driver/drv_registry.h"
#include "driver/drv_test.h"
#include "driver/drv_vectors.h"
#include "fake_i2c.h"
#include "fake_j40.h"
#include "graph/iosched.h"
#include "graph/runtime.h"
#include "graph_env.h"
#include "hal_host.h"
#include "link_env.h"
#include "services/i2cbus.h"
#include "services/safety.h"
#include "services/spibus.h"
#include "services/uartport.h"
#include "sim_harness.h"
#include "test_env.h"
#include "unity.h"

#define HEAD "{'caznic':1,'id':'t','name':'T',"
#define USB  LINK_USB
#define CFG( nodes ) "{'caznic':1,'id':'t','name':'T','nodes':[" nodes "],'links':[]}"

// A flap on I2C 0x40 whose init and write wait between two writes (init well within its 2000 ms budget).
#define SLOW_ACT                                                                                                     \
  "{'driver':1,'requires':2,'id':'act','version':'1.0.0','name':'Flap','summary':'Test actuator','category':'actuator',"         \
  "'i2c':{'addr':['0x40']},'params':[{'id':'off','name':'Off','type':'num','default':16}],"                       \
  "'inputs':[{'id':'pos','name':'Pos','type':'num','default':5}],'outputs':[{'id':'at','name':'At','type':'num'}]," \
  "'init':[{'w':'00 20'},{'wait':1500},{'w':'01 01'}],"                                                          \
  "'write':{'min_ms':0,'ops':[{'w':'06 {pos}'},{'wait':50},{'w':'08 {pos}'}]},'deinit':[{'w':'00 10'}],"          \
  "'poll':{'every_ms':20,'ops':[{'w':'07','r':1,'to':'p'},{'set':{'at':'u8(p,0)'}}]},"                            \
  "'actuator':{'moves':'the flap','safe':['FD {off}']},"                                                         \
  "'tests':[{'name':'t','init':['w 00 20','w 01 01'],'write':['w 06 05','w 08 05'],'safe':['w FD 10']}]}"

// A flap whose poll writes two bytes before it reads: no longer a read while held.
#define WR_ACT                                                                                                       \
  "{'driver':1,'requires':2,'id':'act','version':'1.0.0','name':'Flap','summary':'Test actuator','category':'actuator',"         \
  "'i2c':{'addr':['0x40']},"                                                                                       \
  "'inputs':[{'id':'pos','name':'Pos','type':'num','default':5}],'outputs':[{'id':'at','name':'At','type':'num'}]," \
  "'init':[{'w':'00 20'}],'write':{'min_ms':0,'ops':[{'w':'06 {pos}'}]},"                                         \
  "'poll':{'every_ms':20,'ops':[{'w':'06 {pos}','r':1,'to':'p'},{'set':{'at':'u8(p,0)'}}]},"                      \
  "'actuator':{'moves':'the flap','safe':['FD 10']},"                                                            \
  "'tests':[{'name':'t','init':['w 00 20'],'write':['w 06 05'],'safe':['w FD 10']}]}"

// An SPI flap with a D/C line: its safe bytes are a command.
#define DC_ACT_HEAD                                                                                                  \
  "{'driver':1,'requires':2,'id':'sact','version':'1.0.0','name':'Spi flap','summary':'Test actuator','category':'actuator',"    \
  "'spi':{'hz':1000000,'dc':'io2'},'inputs':[{'id':'pos','name':'Pos','type':'num','default':5}],"              \
  "'init':[{'w':'01'}],'write':{'min_ms':0,'ops':[{'w':'10 {pos}','dc':1}]},'actuator':{'moves':'the flap','safe':['AA']},"

// An SPI valve whose poll is a write-read: held, it sends nothing.
#define SPI_ACT                                                                                                      \
  "{'driver':1,'requires':2,'id':'valve','version':'1.0.0','name':'Spi valve','summary':'Test actuator','category':'actuator',"  \
  "'spi':{'hz':1000000},'inputs':[{'id':'pos','name':'Pos','type':'num','default':5}],"                          \
  "'outputs':[{'id':'at','name':'At','type':'num'}],'init':[{'w':'01'}],'write':{'min_ms':0,'ops':[{'w':'10 {pos}'}]}," \
  "'poll':{'every_ms':20,'ops':[{'w':'07','r':1,'to':'p'},{'set':{'at':'u8(p,0)'}}]},"                            \
  "'actuator':{'moves':'the valve','safe':['AA']},'tests':[{'name':'t','init':['w 01'],'write':['w 10 05'],'safe':['w AA']}]}"

typedef enum { FIX_NONE = 0, FIX_GRAPH, FIX_DEVICE } fixture_t;

static fixture_t   s_fix;
static fake_regs_t s_dev;
static uint64_t    s_nextTickUs;
static bool        s_stopOnInit;   // the device raises STOP when it sees init's first write
static bool        s_stopOnWrite;  // … the write's first write
static bool        s_stopOnPoll;   // … the poll's register pointer
static bool        s_nackReg01;    // the device does not answer writes to register 01
static uint64_t    s_stopUs, s_safeUs, s_lateUs;

static err_t devXfer( void * t_ctx, const uint8_t * t_w, size_t t_wn, uint8_t * t_r, size_t t_rn ) {

  if ( t_wn >= 2 && ( 0x01 == t_w[0] || 0x08 == t_w[0] || 0x00 == t_w[0] ) && s_stopUs && !s_lateUs ) {

    s_lateUs = halNowUs();  // init, write or deinit went on after the cause
  }
  bool raise = ( s_stopOnInit && t_wn >= 2 && 0x00 == t_w[0] && 0x20 == t_w[1] ) ||
               ( s_stopOnWrite && t_wn >= 2 && 0x06 == t_w[0] ) || ( s_stopOnPoll && 1 == t_wn && 0x07 == t_w[0] );
  if ( raise && !s_stopUs ) {

    s_stopUs = halNowUs();
    safetyStop();
  }
  if ( t_wn >= 2 && 0xFD == t_w[0] && !s_safeUs ) {

    s_safeUs = halNowUs();
  }
  if ( s_nackReg01 && t_wn && 0x01 == t_w[0] ) {

    return ERR_NACK;
  }
  return fakeRegsXfer( t_ctx, t_w, t_wn, t_r, t_rn );
}

// ---------------------------------------------------------------- fixtures

static void graphUp( void ) {

  s_fix = FIX_GRAPH;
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
  s_stopOnInit = s_stopOnWrite = s_stopOnPoll = s_nackReg01 = false;
  s_stopUs = s_safeUs = s_lateUs = 0;
  TEST_ASSERT_TRUE( fakeI2cAdd( -1, 0x40, devXfer, &s_dev ) );
  s_nextTickUs = halNowUs();
}

static void deviceUp( void ) {

  s_fix = FIX_DEVICE;
  harnessSetUp();
  linkEnvOpen( USB );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'hello','control':true}" ) );
}

void setUp( void ) { s_fix = FIX_NONE; }

void tearDown( void ) {

  if ( FIX_GRAPH == s_fix ) {

    halHostSetI2c( NULL );
    halHostSetUart( NULL );
    halHostSetSpi( NULL );
    graphEnvTearDown();
    drvRegistryInit();
    safetyInit();
  }
  else if ( FIX_DEVICE == s_fix ) {

    harnessTearDown();
  }
}

static err_t install( const char * t_json ) {

  problem_t     items[4];
  problems_t    p;
  char *        text = graphEnvJson( t_json );
  drv_install_t res;
  problemsInit( &p, items, 4 );
  err_t err = drvRegistryInstall( text, strlen( text ), true, &res, &p );
  memFree( text );
  TEST_ASSERT_EQUAL_MESSAGE( ERR_OK, err, p.count ? items[0].msg : "?" );
  return err;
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

static void load( const char * t_json ) {

  graphEnvLoad( t_json );
  s_nextTickUs = halNowUs() + 10000;
}

static node_ctx_t * node( const char * t_id ) {

  const graph_t * g = runtimeGraph();
  int             k = graphFindNode( g, t_id );
  TEST_ASSERT_TRUE_MESSAGE( k >= 0, t_id );
  return &g->nodes[k];
}

// Transactions with 0x40 since the last fakeI2cLogClear, as "w 00 20; w 07 r1".
static const char * logText( void ) {

  static char out[512];
  out[0] = 0;
  for ( size_t k = 0; k < fakeI2cLogCount(); ++k ) {

    const fake_xfer_t * x = fakeI2cLogAt( k );
    if ( 0x40 != x->addr || !x->wn ) {

      continue;
    }
    size_t n = strlen( out );
    snprintf( out + n, sizeof out - n, "%sw", n ? "; " : "" );
    for ( uint8_t b = 0; b < x->wn && b < sizeof x->w; ++b ) {

      n = strlen( out );
      snprintf( out + n, sizeof out - n, " %02X", x->w[b] );
    }
    if ( x->rn ) {

      n = strlen( out );
      snprintf( out + n, sizeof out - n, " r%u", (unsigned)x->rn );
    }
  }
  return out;
}

// The cause came, nothing of the sequence followed it, and the safe bytes went out within one io cycle (≤ 20 ms).
static void expectHeldAtOnce( void ) {

  TEST_ASSERT_TRUE( s_stopUs > 0 );
  TEST_ASSERT_TRUE_MESSAGE( 0 == s_lateUs, "a byte of the sequence left after the cause" );
  TEST_ASSERT_TRUE_MESSAGE( s_safeUs >= s_stopUs, "no safe bytes" );
  TEST_ASSERT_LESS_OR_EQUAL_UINT64( 20000, s_safeUs - s_stopUs );
}

// ---------------------------------------------------------------- a hold that begins during a sequence

static void test_stop_during_init_ends_it( void ) {

  graphUp();
  install( SLOW_ACT );
  s_stopOnInit = true;
  load( HEAD "'nodes':[{'id':'a','type':'drv:act'}],'links':[]}" );
  runMs( 2000 );
  expectHeldAtOnce();
  TEST_ASSERT_EQUAL_STRING( "w 00 20; w FD 10", logText() );
  TEST_ASSERT_EQUAL_UINT8( NODE_DISARMED, node( "a" )->status );
  TEST_ASSERT_FALSE( node( "a" )->hasErr );  // held is no error
  // the reset starts it again
  s_stopOnInit = false;
  TEST_ASSERT_EQUAL( ERR_OK, safetyReset() );
  runMs( 1600 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "a" )->status );
  TEST_ASSERT_EQUAL_HEX8( 0x01, s_dev.regs[0x01] );
}

static void test_stop_during_write_ends_it( void ) {

  graphUp();
  install( SLOW_ACT );
  load( HEAD "'nodes':[{'id':'a','type':'drv:act'}],'links':[]}" );
  runMs( 2000 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "a" )->status );
  fakeI2cLogClear();
  s_stopOnWrite = true;
  graphEnvLoad( HEAD "'nodes':[{'id':'a','type':'drv:act'},{'id':'c','type':'const_num','params':{'value':9}}],"
                     "'links':[['c.out','a.pos']]}" );
  runMs( 200 );
  expectHeldAtOnce();
  TEST_ASSERT_EQUAL_HEX8( 5, s_dev.regs[0x08] );  // still the position before the hold
  TEST_ASSERT_EQUAL_UINT8( NODE_DISARMED, node( "a" )->status );
}

// drv.test of a declarative actuator: the hold ends the run where it is, and only the safe bytes follow (no deinit).
static void test_drv_test_stops_at_a_hold( void ) {

  graphUp();
  drv_model_t * m    = NULL;
  char *        text = graphEnvJson( SLOW_ACT );
  TEST_ASSERT_EQUAL( ERR_OK, drvLoad( text, strlen( text ), true, &m, NULL ) );
  memFree( text );
  drv_test_args_t a = { .addr = 0x40, .muxCh = -1, .polls = 3, .trace = true };
  char            msg[96];
  cJSON *         r = cJSON_CreateObject();
  s_stopOnInit      = true;
  fakeI2cLogClear();
  TEST_ASSERT_EQUAL( ERR_OK, drvTestRun( m, &a, r, msg, sizeof msg ) );
  expectHeldAtOnce();
  TEST_ASSERT_EQUAL_STRING( "w 00 20; w FD 10", logText() );
  const cJSON * init = cJSON_GetObjectItem( r, "init" );
  TEST_ASSERT_FALSE( cJSON_IsTrue( cJSON_GetObjectItem( init, "ok" ) ) );
  TEST_ASSERT_EQUAL_STRING( "refused", cJSON_GetStringValue( cJSON_GetObjectItem( cJSON_GetObjectItem( init, "err" ), "code" ) ) );
  TEST_ASSERT_EQUAL_INT( 0, cJSON_GetArraySize( cJSON_GetObjectItem( r, "polls" ) ) );
  cJSON_Delete( r );
  // STOP during the first poll: the polls end, deinit is skipped
  safetyInit();
  safetyBootDone();
  s_stopOnInit = false;
  s_stopOnPoll = true;
  s_stopUs = s_safeUs = s_lateUs = 0;
  r                               = cJSON_CreateObject();
  fakeI2cLogClear();
  TEST_ASSERT_EQUAL( ERR_OK, drvTestRun( m, &a, r, msg, sizeof msg ) );
  TEST_ASSERT_EQUAL_STRING( "w 00 20; w 01 01; w 06 05; w 08 05; w 07 r1; w FD 10", logText() );
  TEST_ASSERT_EQUAL_INT( 1, cJSON_GetArraySize( cJSON_GetObjectItem( r, "polls" ) ) );
  cJSON_Delete( r );
  drvModelFree( m );
}

// ---------------------------------------------------------------- what a held actuator may still do

static void test_held_i2c_write_read_writes_one_byte_at_most( void ) {

  graphUp();
  install( WR_ACT );
  load( HEAD "'nodes':[{'id':'a','type':'drv:act'}],'links':[]}" );
  runMs( 100 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "a" )->status );
  safetyStop();
  runMs( 20 );
  fakeI2cLogClear();
  runMs( 100 );
  TEST_ASSERT_EQUAL_UINT8( NODE_DISARMED, node( "a" )->status );
  TEST_ASSERT_EQUAL_STRING( "", logText() );  // the poll writes "06 05" first: it goes quiet
  GRAPH_EXPECT( "a.at", "null" );
}

static void test_held_spi_actuator_sends_no_byte( void ) {

  graphUp();
  install( SPI_ACT );
  fakeJ40Reset();
  load( HEAD "'nodes':[{'id':'v','type':'drv:valve'}],'links':[]}" );
  runMs( 100 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "v" )->status );
  safetyStop();
  runMs( 20 );
  const fake_j40_xfer_t * last = fakeJ40LogAt( fakeJ40LogCount() - 1 );
  TEST_ASSERT_EQUAL_HEX8( 0xAA, last->b[0] );  // the safe bytes
  uint32_t before = fakeJ40Xfers();
  runMs( 200 );
  TEST_ASSERT_EQUAL_UINT32( before, fakeJ40Xfers() );  // its poll would write "07": nothing more
  TEST_ASSERT_EQUAL_UINT8( NODE_DISARMED, node( "v" )->status );
}

// ---------------------------------------------------------------- safe bytes

static void test_spi_safe_bytes_go_with_dc_low( void ) {

  graphUp();
  drv_model_t *       m    = NULL;
  char *              text = graphEnvJson( DC_ACT_HEAD "'tests':[{'name':'t','init':['c 01'],'write':['d 10 05'],'safe':['c AA']}]}" );
  drv_vector_result_t res;
  TEST_ASSERT_EQUAL( ERR_OK, drvLoad( text, strlen( text ), true, &m, NULL ) );
  memFree( text );
  int k = drvVectorsFirstFailure( m, &res );
  TEST_ASSERT_EQUAL_INT_MESSAGE( -1, k, k >= 0 ? res.msg : "" );  // the vectors see a command
  drvModelFree( m );
  install( DC_ACT_HEAD "'tests':[{'name':'t','init':['c 01'],'write':['d 10 05'],'safe':['c AA']}]}" );
  fakeJ40Reset();
  load( HEAD "'nodes':[{'id':'a','type':'drv:sact'}],'links':[]}" );
  runMs( 100 );
  safetyStop();
  runMs( 20 );
  const fake_j40_xfer_t * last = fakeJ40LogAt( fakeJ40LogCount() - 1 );
  TEST_ASSERT_EQUAL_HEX8( 0xAA, last->b[0] );
  TEST_ASSERT_EQUAL_INT8( 0, last->dc );
}

static void test_failed_start_sends_the_safe_bytes( void ) {

  graphUp();
  install( SLOW_ACT );
  s_nackReg01 = true;  // init's second write gets no answer: the flap is awake, its start failed
  load( HEAD "'nodes':[{'id':'a','type':'drv:act'}],'links':[]}" );
  runMs( 30 );  // the first start (its wait takes 1.5 s), no retry yet
  TEST_ASSERT_EQUAL_UINT8( NODE_MISSING, node( "a" )->status );
  TEST_ASSERT_EQUAL_STRING( "w 00 20; w 01 01; w FD 10", logText() );
}

// ---------------------------------------------------------------- the whole device: raw transfers, SPI release

static void ok( const char * t_json ) { cJSON_Delete( linkEnvOk( USB, t_json ) ); }

static void test_raw_transfers_do_not_send_while_stopped( void ) {

  deviceUp();
  ok( "{'cmd':'sim.device.add','driver':'max31855'}" );
  ok( "{'cmd':'sim.device.add','driver':'sht40','addr':'0x44'}" );
  ok( "{'cmd':'safety.stop'}" );
  uint32_t j40 = fakeJ40Xfers(), i2c = fakeI2cXfers();
  TEST_ASSERT_EQUAL_STRING( "refused", linkEnvErr( USB, "{'cmd':'spi.xfer','w':'06 00 00 CD 00'}" ) );
  TEST_ASSERT_NOT_NULL( strstr( linkEnvLastMsg(), "Actuators are held (stopped)" ) );
  TEST_ASSERT_EQUAL_STRING( "refused", linkEnvErr( USB, "{'cmd':'spi.xfer','w':'9F','r':2}" ) );
  TEST_ASSERT_EQUAL_STRING( "refused", linkEnvErr( USB, "{'cmd':'spi.xfer','w':'01 02','duplex':true}" ) );
  TEST_ASSERT_EQUAL_STRING( "refused", linkEnvErr( USB, "{'cmd':'uart.xfer','baud':115200,'tx':'FF FF 01 05 03 1E 00 02 D6'}" ) );
  TEST_ASSERT_EQUAL_STRING( "refused", linkEnvErr( USB, "{'cmd':'i2c.xfer','addr':'0x44','w':'FD'}" ) );
  TEST_ASSERT_EQUAL_STRING( "refused", linkEnvErr( USB, "{'cmd':'i2c.xfer','addr':'0x44','w':'FD 00','r':2}" ) );
  TEST_ASSERT_EQUAL_UINT32( j40, fakeJ40Xfers() );
  TEST_ASSERT_EQUAL_UINT32( i2c, fakeI2cXfers() );
  // reads go on: an SPI read clocks out zeros, a UART receive, an I2C register pointer and its read
  ok( "{'cmd':'spi.xfer','r':4}" );
  ok( "{'cmd':'uart.xfer','baud':9600,'rx':1,'timeout_ms':5}" );
  ok( "{'cmd':'i2c.xfer','addr':'0x44','w':'FD','r':6}" );
  ok( "{'cmd':'i2c.xfer','addr':'0x44','r':6}" );
  ok( "{'cmd':'safety.reset'}" );
  ok( "{'cmd':'spi.xfer','w':'06 00 00 CD 00'}" );
  // an unarmed preview holds actuators, not the bus tools
  safetySetPreview( true );
  TEST_ASSERT_TRUE( safetyActuatorsHeld() );
  ok( "{'cmd':'spi.xfer','w':'9F'}" );
  ok( "{'cmd':'uart.xfer','baud':115200,'tx':'FF'}" );
  ok( "{'cmd':'i2c.xfer','addr':'0x44','w':'FD'}" );
  safetySetPreview( false );
}

// Config A: an SPI sensor and an RS-485 relay board (IO2 = DE). Config B: the relay board alone. The swap releases
// SPI while the UART stays open with the same settings, so nothing opens it again: IO2 must stay its direction line.
static void test_spi_release_keeps_the_rs485_line( void ) {

  deviceUp();
  ok( "{'cmd':'sim.device.add','driver':'max31855'}" );
  ok( "{'cmd':'sim.device.add','driver':'modbus_relay4'}" );
  harnessLoad( CFG( "{'id':'tc','type':'drv:max31855'},{'id':'r','type':'drv:modbus_relay4'}" ) );
  harnessRun( 2000 );
  TEST_ASSERT_EQUAL_INT( NODE_OK, harnessNodeState( "r" ) );
  TEST_ASSERT_EQUAL_UINT8( HOST_IO2_DE, halHostBoard()->j40Io2 );
  uint32_t releases = halHostBoard()->spiReleases;
  uint32_t opens    = halHostBoard()->j40UartOpens;
  harnessLoad( CFG( "{'id':'r','type':'drv:modbus_relay4'}" ) );
  harnessRun( 500 );
  TEST_ASSERT_TRUE( halHostBoard()->spiReleases > releases );
  TEST_ASSERT_EQUAL_UINT32( opens, halHostBoard()->j40UartOpens );
  TEST_ASSERT_TRUE( halHostBoard()->j40UartOpen );
  TEST_ASSERT_EQUAL_UINT8( HOST_IO2_DE, halHostBoard()->j40Io2 );
  // a raw read on the free chip select IO10, then a new generation: the same
  ok( "{'cmd':'spi.xfer','r':4}" );
  releases = halHostBoard()->spiReleases;
  harnessLoad( CFG( "{'id':'r','type':'drv:modbus_relay4','params':{'unit':1}}" ) );
  harnessRun( 500 );
  TEST_ASSERT_TRUE( halHostBoard()->spiReleases > releases );
  TEST_ASSERT_EQUAL_UINT8( HOST_IO2_DE, halHostBoard()->j40Io2 );
  TEST_ASSERT_EQUAL_INT( NODE_OK, harnessNodeState( "r" ) );
  // IO2 as an SPI display's D/C line floats again when SPI is released
  harnessLoad( CFG( "{'id':'d','type':'drv:ssd1306_spi_128x64'}" ) );
  harnessRun( 300 );
  TEST_ASSERT_EQUAL_UINT8( HOST_IO2_DC, halHostBoard()->j40Io2 );
  harnessLoad( CFG( "" ) );
  harnessRun( 50 );
  TEST_ASSERT_EQUAL_UINT8( HOST_IO2_FLOAT, halHostBoard()->j40Io2 );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_stop_during_init_ends_it );
  RUN_TEST( test_stop_during_write_ends_it );
  RUN_TEST( test_drv_test_stops_at_a_hold );
  RUN_TEST( test_held_i2c_write_read_writes_one_byte_at_most );
  RUN_TEST( test_held_spi_actuator_sends_no_byte );
  RUN_TEST( test_spi_safe_bytes_go_with_dc_low );
  RUN_TEST( test_failed_start_sends_the_safe_bytes );
  RUN_TEST( test_raw_transfers_do_not_send_while_stopped );
  RUN_TEST( test_spi_release_keeps_the_rs485_line );
  return UNITY_END();
}
