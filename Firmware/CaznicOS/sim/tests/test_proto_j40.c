// test_proto_j40.c – J40 modules on the simulated device (proposal §2, M21): raw spi.xfer and uart.xfer with their
// refusals, sim.device.add / remove / get for SPI and UART replays, driver nodes polling them in a running graph,
// the UART handed back when no configuration uses it, drv.test for J40 drivers, and a colour display's frames.
#include <string.h>

#include "base/mem.h"
#include "caznic/limits.h"
#include "fake_j40.h"
#include "link_env.h"
#include "sim_harness.h"
#include "test_env.h"
#include "unity.h"

#define USB LINK_USB
#define CFG( nodes ) "{'caznic':1,'id':'t','name':'T','nodes':[" nodes "],'links':[]}"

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

static double num( const cJSON * t_obj, const char * t_key ) { return cJSON_GetNumberValue( cJSON_GetObjectItem( t_obj, t_key ) ); }

static void ok( const char * t_json ) { cJSON_Delete( linkEnvOk( USB, t_json ) ); }

// ---------------------------------------------------------------- raw transfers

static void test_spi_xfer( void ) {

  ok( "{'cmd':'sim.device.add','driver':'max31855'}" );
  cJSON * r = linkEnvOk( USB, "{'cmd':'spi.xfer','r':4}" );
  TEST_ASSERT_EQUAL_STRING( "01 90 17 80", str( r, "r" ) );  // the replay answers from the vector
  TEST_ASSERT_TRUE( num( r, "ms" ) > 0 );
  cJSON_Delete( r );
  TEST_ASSERT_EQUAL_UINT8( 0, fakeJ40LogAt( fakeJ40LogCount() - 1 )->cs );
  r = linkEnvOk( USB, "{'cmd':'spi.xfer','cs':'io2','w':'9F','r':2}" );  // nobody on IO2: MISO idles high
  TEST_ASSERT_EQUAL_STRING( "FF FF", str( r, "r" ) );
  cJSON_Delete( r );
  r = linkEnvOk( USB, "{'cmd':'spi.xfer','cs':'io2','w':'01 02 03','duplex':true}" );
  TEST_ASSERT_EQUAL_STRING( "FF FF FF", str( r, "r" ) );
  cJSON_Delete( r );
  ok( "{'cmd':'spi.xfer','w':'2C','dc':0,'hz':8000000,'mode':3}" );
  TEST_ASSERT_EQUAL_INT8( 0, fakeJ40LogAt( fakeJ40LogCount() - 1 )->dc );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'spi.xfer','cs':'io2','dc':1,'w':'00'}" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'spi.xfer','w':'00','r':1,'duplex':true}" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'spi.xfer','cs':'io3','r':1}" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'spi.xfer','hz':50000000,'r':1}" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'spi.xfer','w':'XY'}" ) );
}

static void test_uart_xfer( void ) {

  ok( "{'cmd':'sim.device.add','driver':'mhz19'}" );
  cJSON * r = linkEnvOk( USB, "{'cmd':'uart.xfer','baud':9600,'tx':'FF 01 86 00 00 00 00 00 79','rx':9}" );
  TEST_ASSERT_EQUAL_STRING( "FF 86 03 20 3C 00 00 00 1B", str( r, "rx" ) );
  TEST_ASSERT_EQUAL_DOUBLE( 9, num( r, "got" ) );
  TEST_ASSERT_TRUE( cJSON_IsFalse( cJSON_GetObjectItem( r, "timeout" ) ) );
  cJSON_Delete( r );
  TEST_ASSERT_FALSE( halHostBoard()->j40UartOpen );  // the console has the pads again
  TEST_ASSERT_EQUAL_UINT32( 9600, halHostBoard()->j40Uart.baud );
  // a command the sensor does not know: no answer
  r = linkEnvOk( USB, "{'cmd':'uart.xfer','baud':9600,'tx':'FF 01 99','rx':9,'timeout_ms':30}" );
  TEST_ASSERT_EQUAL_STRING( "", str( r, "rx" ) );
  TEST_ASSERT_EQUAL_DOUBLE( 0, num( r, "got" ) );
  TEST_ASSERT_TRUE( cJSON_IsTrue( cJSON_GetObjectItem( r, "timeout" ) ) );
  cJSON_Delete( r );
  // up to an end byte
  r = linkEnvOk( USB, "{'cmd':'uart.xfer','baud':9600,'format':'8N1','tx':'FF 01 86 00 00 00 00 00 79','until':'03'}" );
  TEST_ASSERT_EQUAL_STRING( "FF 86 03", str( r, "rx" ) );
  cJSON_Delete( r );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'uart.xfer','tx':'00'}" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'uart.xfer','baud':9600,'format':'9N1'}" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'uart.xfer','baud':9600,'until':'0A0D'}" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'uart.xfer','baud':300}" ) );
}

// A running node owns its chip select or the UART: raw access and drv.test are refused, the other chip select is free.
static void test_in_use( void ) {

  ok( "{'cmd':'sim.device.add','driver':'max31855'}" );
  ok( "{'cmd':'sim.device.add','driver':'mhz19'}" );
  harnessLoad( CFG( "{'id':'tc','type':'drv:max31855'},{'id':'air','type':'drv:mhz19'}" ) );
  TEST_ASSERT_EQUAL_STRING( "in_use", linkEnvErr( USB, "{'cmd':'spi.xfer','r':4}" ) );
  TEST_ASSERT_NOT_NULL( strstr( linkEnvLastMsg(), "\"tc\"" ) );
  ok( "{'cmd':'spi.xfer','cs':'io2','r':4}" );
  TEST_ASSERT_EQUAL_STRING( "in_use", linkEnvErr( USB, "{'cmd':'spi.xfer','dc':1,'w':'00'}" ) );
  TEST_ASSERT_EQUAL_STRING( "in_use", linkEnvErr( USB, "{'cmd':'uart.xfer','baud':9600,'rx':1}" ) );
  TEST_ASSERT_EQUAL_STRING( "in_use", linkEnvErr( USB, "{'cmd':'drv.test','id':'mhz19','polls':1}" ) );
  TEST_ASSERT_EQUAL_STRING( "in_use", linkEnvErr( USB, "{'cmd':'drv.test','id':'max31855','polls':1}" ) );
  cJSON_Delete( linkEnvOk( USB, "{'cmd':'drv.test','id':'max31855','cs':'io2','polls':1}" ) );
}

// ---------------------------------------------------------------- the simulator

static void test_sim_devices( void ) {

  ok( "{'cmd':'sim.device.add','driver':'max31855','cs':'io2'}" );
  ok( "{'cmd':'sim.device.add','driver':'mhz19'}" );
  TEST_ASSERT_EQUAL_STRING( "exists", linkEnvErr( USB, "{'cmd':'sim.device.add','driver':'max31855','cs':'io2'}" ) );
  TEST_ASSERT_EQUAL_STRING( "exists", linkEnvErr( USB, "{'cmd':'sim.device.add','driver':'mhz19'}" ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'sim.device.add','driver':'max31855','cs':'io9'}" ) );
  cJSON *       r    = linkEnvOk( USB, "{'cmd':'sim.get'}" );
  const cJSON * devs = cJSON_GetObjectItem( r, "devices" );
  bool          spi = false, uart = false;
  const cJSON * it;
  cJSON_ArrayForEach( it, devs ) {

    spi  = spi || ( 0 == strcmp( str( it, "driver" ), "max31855" ) && 0 == strcmp( str( it, "bus" ), "spi" ) &&
                   0 == strcmp( str( it, "cs" ), "io2" ) );
    uart = uart || ( 0 == strcmp( str( it, "driver" ), "mhz19" ) && 0 == strcmp( str( it, "bus" ), "uart" ) );
  }
  cJSON_Delete( r );
  TEST_ASSERT_TRUE( spi );
  TEST_ASSERT_TRUE( uart );
  ok( "{'cmd':'sim.device.remove','cs':'io2'}" );
  ok( "{'cmd':'sim.device.remove','uart':true}" );
  TEST_ASSERT_EQUAL_STRING( "not_found", linkEnvErr( USB, "{'cmd':'sim.device.remove','cs':'io2'}" ) );
  TEST_ASSERT_EQUAL_STRING( "not_found", linkEnvErr( USB, "{'cmd':'sim.device.remove','uart':true}" ) );
}

static void test_nodes_poll_and_uart_is_handed_back( void ) {

  ok( "{'cmd':'sim.device.add','driver':'max31855'}" );
  ok( "{'cmd':'sim.device.add','driver':'mhz19'}" );
  harnessLoad( CFG( "{'id':'tc','type':'drv:max31855'},{'id':'air','type':'drv:mhz19'}" ) );
  harnessRun( 3000 );
  TEST_ASSERT_EQUAL_INT( NODE_OK, harnessNodeState( "tc" ) );
  TEST_ASSERT_EQUAL_INT( NODE_OK, harnessNodeState( "air" ) );
  GRAPH_EXPECT( "tc.temperature", "25" );
  GRAPH_EXPECT( "tc.cold_junction", "23.5" );
  GRAPH_EXPECT( "tc.fault", "false" );
  GRAPH_EXPECT( "air.co2", "800" );
  TEST_ASSERT_TRUE( halHostBoard()->j40UartOpen );
  TEST_ASSERT_EQUAL_UINT32( 9600, halHostBoard()->j40Uart.baud );
  TEST_ASSERT_NOT_NULL( linkEnvFind( USB, "J40 UART open at 9600 baud" ) );
  uint32_t releases = halHostBoard()->spiReleases;
  harnessLoad( CFG( "" ) );
  harnessRun( 100 );
  TEST_ASSERT_FALSE( halHostBoard()->j40UartOpen );
  TEST_ASSERT_TRUE( halHostBoard()->spiReleases > releases );
}

// The sensor unplugged: the node misses its answers and says so in words.
static void test_uart_device_missing( void ) {

  harnessLoad( CFG( "{'id':'air','type':'drv:mhz19'}" ) );
  harnessRun( 9000 );
  TEST_ASSERT_NOT_EQUAL( NODE_OK, harnessNodeState( "air" ) );
  GRAPH_EXPECT( "air.co2", "null" );
}

static void test_drv_test_on_j40( void ) {

  ok( "{'cmd':'sim.device.add','driver':'max31855'}" );
  ok( "{'cmd':'sim.device.add','driver':'mhz19'}" );
  cJSON * r = linkEnvOk( USB, "{'cmd':'drv.test','id':'max31855','polls':1,'trace':true}" );
  cJSON * out = cJSON_GetObjectItem( cJSON_GetArrayItem( cJSON_GetObjectItem( r, "polls" ), 0 ), "outputs" );
  TEST_ASSERT_EQUAL_DOUBLE( 25, num( out, "temperature" ) );
  bool          sawRead = false;
  const cJSON * t;
  cJSON_ArrayForEach( t, cJSON_GetObjectItem( r, "trace" ) ) {

    sawRead = sawRead || ( str( t, "r" ) && 0 == strcmp( str( t, "r" ), "01 90 17 80" ) );
  }
  TEST_ASSERT_TRUE( sawRead );
  cJSON_Delete( r );
  r   = linkEnvOk( USB, "{'cmd':'drv.test','id':'mhz19','polls':1,'trace':true}" );
  out = cJSON_GetObjectItem( cJSON_GetArrayItem( cJSON_GetObjectItem( r, "polls" ), 0 ), "outputs" );
  TEST_ASSERT_EQUAL_DOUBLE( 800, num( out, "co2" ) );
  bool sawTx = false, sawRx = false;
  cJSON_ArrayForEach( t, cJSON_GetObjectItem( r, "trace" ) ) {

    sawTx = sawTx || ( str( t, "tx" ) && 0 == strcmp( str( t, "tx" ), "FF 01 86 00 00 00 00 00 79" ) );
    sawRx = sawRx || ( str( t, "rx" ) && 0 == strcmp( str( t, "rx" ), "FF 86 03 20 3C 00 00 00 1B" ) );
  }
  TEST_ASSERT_TRUE( sawTx );
  TEST_ASSERT_TRUE( sawRx );
  cJSON_Delete( r );
  TEST_ASSERT_FALSE( halHostBoard()->j40UartOpen );  // drv.test gives the UART back
  TEST_ASSERT_EQUAL_STRING( "bad_args", linkEnvErr( USB, "{'cmd':'drv.test','id':'max31855','cs':'io5'}" ) );
}

// A colour display gets its picture as RGB565 rows with D/C high.
static void test_colour_display_frames( void ) {

  ok( "{'cmd':'sim.device.add','driver':'st7735_160x128'}" );
  harnessLoad( CFG( "{'id':'tft','type':'drv:st7735_160x128'}" ) );
  harnessRun( 1000 );
  TEST_ASSERT_EQUAL_INT( NODE_OK, harnessNodeState( "tft" ) );
  size_t rows = 0;
  for ( size_t k = 0; k < fakeJ40LogCount(); ++k ) {

    const fake_j40_xfer_t * x = fakeJ40LogAt( k );
    rows += !x->uart && 1 == x->dc && 320 == x->n;
  }
  TEST_ASSERT_TRUE( rows > 0 );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_spi_xfer );
  RUN_TEST( test_uart_xfer );
  RUN_TEST( test_in_use );
  RUN_TEST( test_sim_devices );
  RUN_TEST( test_nodes_poll_and_uart_is_handed_back );
  RUN_TEST( test_uart_device_missing );
  RUN_TEST( test_drv_test_on_j40 );
  RUN_TEST( test_colour_display_frames );
  return UNITY_END();
}
