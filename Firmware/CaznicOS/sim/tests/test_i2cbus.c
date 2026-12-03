// test_i2cbus.c – Shared Qwiic bus (PLAN §3.1, §5.4): PCA9546 channel selection only on change, argument checks,
// error counting, protected addresses, recovery and the scan over the main segment and every channel.
#include <string.h>

#include "fake_i2c.h"
#include "hal_host.h"
#include "services/i2cbus.h"
#include "test_env.h"
#include "unity.h"

static fake_regs_t s_main, s_ch1, s_ch3;

void setUp( void ) {

  testEnvBase();
  halHostBoard()->rails[RAIL_3V3_EXT] = true;
  memset( &s_main, 0, sizeof s_main );
  memset( &s_ch1, 0, sizeof s_ch1 );
  memset( &s_ch3, 0, sizeof s_ch3 );
  fakeI2cReset();
  i2cbusInit();
}

void tearDown( void ) { halHostSetI2c( NULL ); }

static void test_without_multiplexer( void ) {

  uint8_t w[2] = { 0x10, 0x42 }, r = 0;
  TEST_ASSERT_TRUE( fakeI2cAdd( -1, 0x44, fakeRegsXfer, &s_main ) );
  i2cbusConfigure( 100000, -1 );
  TEST_ASSERT_EQUAL_UINT32( 100000, halHostBoard()->i2cSpeed );
  TEST_ASSERT_EQUAL_INT( -1, i2cbusMux() );
  TEST_ASSERT_EQUAL( ERR_OK, i2cbusXfer( -1, 0x44, w, 2, NULL, 0 ) );
  TEST_ASSERT_EQUAL( ERR_OK, i2cbusXfer( -1, 0x44, w, 1, &r, 1 ) );
  TEST_ASSERT_EQUAL_HEX8( 0x42, r );
  TEST_ASSERT_EQUAL( ERR_BAD_ARGS, i2cbusXfer( 0, 0x44, w, 1, NULL, 0 ) );  // channel without a multiplexer
  TEST_ASSERT_EQUAL( ERR_BAD_ARGS, i2cbusXfer( 4, 0x44, w, 1, NULL, 0 ) );
  uint8_t big[kI2cXferMax + 1] = { 0 };
  TEST_ASSERT_EQUAL( ERR_BAD_ARGS, i2cbusXfer( -1, 0x44, big, sizeof big, NULL, 0 ) );
  TEST_ASSERT_EQUAL( ERR_NACK, i2cbusXfer( -1, 0x50, w, 1, NULL, 0 ) );
  TEST_ASSERT_EQUAL_UINT32( 1, i2cbusErrors() );  // argument errors do not count, bus errors do
  TEST_ASSERT_TRUE( i2cbusProtected( 0x45 ) );
  TEST_ASSERT_FALSE( i2cbusProtected( 0x70 ) );
  // rail off: pull-ups unpowered
  halHostBoard()->rails[RAIL_3V3_EXT] = false;
  TEST_ASSERT_EQUAL( ERR_BUS, i2cbusXfer( -1, 0x44, w, 1, NULL, 0 ) );
  TEST_ASSERT_EQUAL( ERR_BUS, i2cbusRecover() );
}

static void test_channel_selected_only_on_change( void ) {

  uint8_t w = 0x00;
  fakeI2cSetMux( 0x70 );
  TEST_ASSERT_TRUE( fakeI2cAdd( 1, 0x44, fakeRegsXfer, &s_ch1 ) );
  TEST_ASSERT_TRUE( fakeI2cAdd( 3, 0x44, fakeRegsXfer, &s_ch3 ) );
  i2cbusConfigure( 400000, 0x70 );
  TEST_ASSERT_TRUE( i2cbusProtected( 0x70 ) );
  TEST_ASSERT_EQUAL( ERR_OK, i2cbusXfer( 1, 0x44, &w, 1, NULL, 0 ) );
  TEST_ASSERT_EQUAL( ERR_OK, i2cbusXfer( 1, 0x44, &w, 1, NULL, 0 ) );
  TEST_ASSERT_EQUAL_UINT32( 3, fakeI2cXfers() );  // select + 2
  TEST_ASSERT_EQUAL( ERR_OK, i2cbusXfer( 3, 0x44, &w, 1, NULL, 0 ) );
  TEST_ASSERT_EQUAL_UINT32( 5, fakeI2cXfers() );  // select again
  TEST_ASSERT_EQUAL_HEX8( 0x70, fakeI2cLogAt( 3 )->addr );
  TEST_ASSERT_EQUAL_HEX8( 0x08, fakeI2cLogAt( 3 )->w[0] );
  TEST_ASSERT_EQUAL_INT( 3, fakeI2cLogAt( 4 )->muxCh );
  // the main segment needs no selection (channel 3 stays connected, as on the real PCA9546)
  uint32_t before = fakeI2cXfers();
  TEST_ASSERT_EQUAL( ERR_NACK, i2cbusXfer( -1, 0x50, &w, 1, NULL, 0 ) );
  TEST_ASSERT_EQUAL_UINT32( before + 1, fakeI2cXfers() );
  // recovery forgets the channel: the next transaction selects again
  before = fakeI2cXfers();
  TEST_ASSERT_EQUAL( ERR_OK, i2cbusRecover() );
  TEST_ASSERT_EQUAL( ERR_OK, i2cbusXfer( 3, 0x44, &w, 1, NULL, 0 ) );
  TEST_ASSERT_EQUAL_UINT32( before + 2, fakeI2cXfers() );
  // reconfiguring forgets it too
  i2cbusConfigure( 400000, 0x70 );
  before = fakeI2cXfers();
  TEST_ASSERT_EQUAL( ERR_OK, i2cbusXfer( 3, 0x44, &w, 1, NULL, 0 ) );
  TEST_ASSERT_EQUAL_UINT32( before + 2, fakeI2cXfers() );
}

typedef struct {
  int     n;
  int     ch[16];
  uint8_t addr[16];
} scan_t;

static void onFound( void * t_ctx, int t_ch, uint8_t t_addr ) {

  scan_t * s = t_ctx;
  if ( s->n < 16 ) {

    s->ch[s->n]   = t_ch;
    s->addr[s->n] = t_addr;
    s->n++;
  }
}

static void test_scan( void ) {

  scan_t s = { 0 };
  TEST_ASSERT_TRUE( fakeI2cAdd( -1, 0x44, fakeRegsXfer, &s_main ) );
  TEST_ASSERT_TRUE( fakeI2cAdd( 1, 0x29, fakeRegsXfer, &s_ch1 ) );
  TEST_ASSERT_TRUE( fakeI2cAdd( 3, 0x29, fakeRegsXfer, &s_ch3 ) );
  // without a multiplexer configured only the main segment is scanned
  i2cbusConfigure( 400000, -1 );
  i2cbusScan( onFound, &s );
  TEST_ASSERT_EQUAL_INT( 1, s.n );
  TEST_ASSERT_EQUAL_HEX8( 0x44, s.addr[0] );
  // with a multiplexer: the main segment once (channel -1, the multiplexer included), then each channel
  memset( &s, 0, sizeof s );
  fakeI2cSetMux( 0x70 );
  i2cbusConfigure( 400000, 0x70 );
  i2cbusScan( onFound, &s );
  TEST_ASSERT_EQUAL_INT( 4, s.n );
  TEST_ASSERT_EQUAL_INT( -1, s.ch[0] );
  TEST_ASSERT_EQUAL_HEX8( 0x44, s.addr[0] );
  TEST_ASSERT_EQUAL_INT( -1, s.ch[1] );
  TEST_ASSERT_EQUAL_HEX8( 0x70, s.addr[1] );
  TEST_ASSERT_EQUAL_INT( 1, s.ch[2] );
  TEST_ASSERT_EQUAL_HEX8( 0x29, s.addr[2] );
  TEST_ASSERT_EQUAL_INT( 3, s.ch[3] );
  // a device unplugged no longer answers
  fakeI2cSetPresent( 1, 0x29, false );
  memset( &s, 0, sizeof s );
  i2cbusScan( onFound, &s );
  TEST_ASSERT_EQUAL_INT( 3, s.n );
}

static void test_timing( void ) {

  uint64_t t0 = i2cbusNowUs();
  i2cbusWaitUs( 2500 );
  TEST_ASSERT_EQUAL_UINT64( t0 + 2500, i2cbusNowUs() );
  i2cbusWaitUs( 300 );
  TEST_ASSERT_EQUAL_UINT64( t0 + 2800, i2cbusNowUs() );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_without_multiplexer );
  RUN_TEST( test_channel_selected_only_on_change );
  RUN_TEST( test_scan );
  RUN_TEST( test_timing );
  return UNITY_END();
}
