// test_i2cbus.c – Shared Qwiic bus (PLAN §3.1, §5.4): PCA9546 segment selection before every transaction, argument
// checks, error counting, protected addresses, recovery of a stuck bus and the scan over every segment.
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
  uint8_t big[kI2cXferBig + 1] = { 0 };  // code blocks move up to 256 bytes per direction (M23); callers cap lower
  TEST_ASSERT_EQUAL( ERR_BAD_ARGS, i2cbusXfer( -1, 0x44, big, sizeof big, NULL, 0 ) );
  TEST_ASSERT_EQUAL( ERR_BAD_ARGS, i2cbusXfer( -1, 0x44, w, 1, big, sizeof big ) );
  TEST_ASSERT_EQUAL( ERR_NACK, i2cbusXfer( -1, 0x50, w, 1, NULL, 0 ) );
  TEST_ASSERT_EQUAL_UINT32( 1, i2cbusErrors() );  // argument errors do not count, bus errors do
  TEST_ASSERT_TRUE( i2cbusProtected( 0x45 ) );
  TEST_ASSERT_FALSE( i2cbusProtected( 0x70 ) );
  // rail off: pull-ups unpowered
  halHostBoard()->rails[RAIL_3V3_EXT] = false;
  TEST_ASSERT_EQUAL( ERR_BUS, i2cbusXfer( -1, 0x44, w, 1, NULL, 0 ) );
  TEST_ASSERT_EQUAL( ERR_BUS, i2cbusRecover() );
}

static void test_segment_selected_before_every_transaction( void ) {

  uint8_t w = 0x00;
  fakeI2cSetMux( 0x70 );
  TEST_ASSERT_TRUE( fakeI2cAdd( 1, 0x44, fakeRegsXfer, &s_ch1 ) );
  TEST_ASSERT_TRUE( fakeI2cAdd( 3, 0x44, fakeRegsXfer, &s_ch3 ) );
  i2cbusConfigure( 400000, 0x70 );
  TEST_ASSERT_TRUE( i2cbusProtected( 0x70 ) );
  TEST_ASSERT_EQUAL( ERR_OK, i2cbusXfer( 1, 0x44, &w, 1, NULL, 0 ) );
  TEST_ASSERT_EQUAL( ERR_OK, i2cbusXfer( 1, 0x44, &w, 1, NULL, 0 ) );
  TEST_ASSERT_EQUAL_UINT32( 4, fakeI2cXfers() );  // (select + transaction) × 2
  TEST_ASSERT_EQUAL_HEX8( 0x70, fakeI2cLogAt( 2 )->addr );
  TEST_ASSERT_EQUAL_HEX8( 0x02, fakeI2cLogAt( 2 )->w[0] );
  TEST_ASSERT_EQUAL( ERR_OK, i2cbusXfer( 3, 0x44, &w, 1, NULL, 0 ) );
  TEST_ASSERT_EQUAL_HEX8( 0x08, fakeI2cLogAt( 4 )->w[0] );
  TEST_ASSERT_EQUAL_INT( 3, fakeI2cLogAt( 5 )->muxCh );
  // the main segment switches every channel off first
  TEST_ASSERT_EQUAL( ERR_NACK, i2cbusXfer( -1, 0x44, &w, 1, NULL, 0 ) );  // the channel 3 device is cut off
  TEST_ASSERT_EQUAL_HEX8( 0x00, fakeI2cLogAt( 6 )->w[0] );
  // a multiplexer that was power-cycled (all channels off) is set again by the next transaction
  fakeI2cSetMux( 0x70 );
  TEST_ASSERT_EQUAL( ERR_OK, i2cbusXfer( 3, 0x44, &w, 1, NULL, 0 ) );
  const fake_xfer_t * last = fakeI2cLogAt( fakeI2cLogCount() - 1 );
  TEST_ASSERT_TRUE( last->acked );
  TEST_ASSERT_EQUAL_INT( 3, last->muxCh );
}

static void test_main_segment_cuts_off_the_channels( void ) {

  uint8_t r = 0, reg = 0x00;
  s_main.regs[0] = 0xA1;
  s_ch1.regs[0]  = 0x5C;
  fakeI2cSetMux( 0x70 );
  TEST_ASSERT_TRUE( fakeI2cAdd( -1, 0x44, fakeRegsXfer, &s_main ) );  // used by a node
  TEST_ASSERT_TRUE( fakeI2cAdd( 1, 0x44, fakeRegsXfer, &s_ch1 ) );    // a stray breakout, not in the configuration
  TEST_ASSERT_TRUE( fakeI2cAdd( 1, 0x29, fakeRegsXfer, &s_ch3 ) );    // used by a node on channel 1
  i2cbusConfigure( 400000, 0x70 );
  TEST_ASSERT_EQUAL( ERR_OK, i2cbusXfer( 1, 0x29, &reg, 1, &r, 1 ) );
  TEST_ASSERT_EQUAL( ERR_OK, i2cbusXfer( -1, 0x44, &reg, 1, &r, 1 ) );
  TEST_ASSERT_EQUAL_HEX8( 0xA1, r );  // channel 1 was switched off: no collision (0xA1 & 0x5C)
}

static void test_missing_multiplexer_keeps_the_main_segment( void ) {

  uint8_t w = 0x00;
  TEST_ASSERT_TRUE( fakeI2cAdd( -1, 0x45, fakeRegsXfer, &s_main ) );  // the on-board INA237
  i2cbusConfigure( 400000, 0x70 );                                       // configured, but not plugged in
  TEST_ASSERT_EQUAL( ERR_OK, i2cbusXfer( -1, 0x45, &w, 1, NULL, 0 ) );
  TEST_ASSERT_EQUAL( ERR_NACK, i2cbusXfer( 2, 0x44, &w, 1, NULL, 0 ) );  // a channel needs the multiplexer
  TEST_ASSERT_EQUAL_UINT32( 1, i2cbusErrors() );
}

// A main-segment transaction whose "all channels off" failed on the bus does not run: the channel may still be
// connected and its devices would answer too.
static void test_failed_channel_off_fails_the_transaction( void ) {

  uint8_t r = 0, reg = 0x00;
  s_main.regs[0] = 0xA1;
  s_ch1.regs[0]  = 0x5C;
  fakeI2cSetMux( 0x70 );
  TEST_ASSERT_TRUE( fakeI2cAdd( -1, 0x44, fakeRegsXfer, &s_main ) );
  TEST_ASSERT_TRUE( fakeI2cAdd( 1, 0x44, fakeRegsXfer, &s_ch1 ) );  // a stray breakout at the same address
  TEST_ASSERT_TRUE( fakeI2cAdd( 1, 0x29, fakeRegsXfer, &s_ch3 ) );  // used by a node on channel 1
  i2cbusConfigure( 400000, 0x70 );
  TEST_ASSERT_EQUAL( ERR_OK, i2cbusXfer( 1, 0x29, &reg, 1, &r, 1 ) );  // channel 1 is on now
  uint32_t before = fakeI2cXfers();
  fakeI2cFailNext( 0x70, ERR_BUS );
  TEST_ASSERT_EQUAL( ERR_BUS, i2cbusXfer( -1, 0x44, &reg, 1, &r, 1 ) );
  TEST_ASSERT_EQUAL_UINT32( before + 1, fakeI2cXfers() );  // only the failed select
  TEST_ASSERT_EQUAL_UINT32( 1, i2cbusErrors() );
  // the next one switches the channel off and reads the main device alone
  TEST_ASSERT_EQUAL( ERR_OK, i2cbusXfer( -1, 0x44, &reg, 1, &r, 1 ) );
  TEST_ASSERT_EQUAL_HEX8( 0xA1, r );
}

static void test_stuck_bus_recovers( void ) {

  uint8_t w = 0x00;
  TEST_ASSERT_TRUE( fakeI2cAdd( -1, 0x44, fakeRegsXfer, &s_main ) );
  i2cbusConfigure( 400000, -1 );
  halHostAdvanceUs( 2000000 );
  // a device cut off mid-byte holds SDA low: the failing transaction clocks it free
  halHostBoard()->i2cSdaStuck = true;
  TEST_ASSERT_EQUAL( ERR_BUS, i2cbusXfer( -1, 0x44, &w, 1, NULL, 0 ) );
  TEST_ASSERT_EQUAL_UINT32( 1, halHostBoard()->i2cRecovers );
  TEST_ASSERT_EQUAL_UINT32( 1, i2cbusRecoveries() );
  TEST_ASSERT_EQUAL( ERR_OK, i2cbusXfer( -1, 0x44, &w, 1, NULL, 0 ) );
  // at most once per second
  halHostBoard()->i2cSdaStuck = true;
  TEST_ASSERT_EQUAL( ERR_BUS, i2cbusXfer( -1, 0x44, &w, 1, NULL, 0 ) );
  TEST_ASSERT_EQUAL_UINT32( 1, i2cbusRecoveries() );
  halHostAdvanceUs( 1000000 );
  TEST_ASSERT_EQUAL( ERR_BUS, i2cbusXfer( -1, 0x44, &w, 1, NULL, 0 ) );
  TEST_ASSERT_EQUAL_UINT32( 2, i2cbusRecoveries() );
  TEST_ASSERT_EQUAL( ERR_OK, i2cbusXfer( -1, 0x44, &w, 1, NULL, 0 ) );
  // a NACK means the bus works: no recovery
  TEST_ASSERT_EQUAL( ERR_NACK, i2cbusXfer( -1, 0x50, &w, 1, NULL, 0 ) );
  halHostAdvanceUs( 2000000 );
  TEST_ASSERT_EQUAL( ERR_NACK, i2cbusXfer( -1, 0x50, &w, 1, NULL, 0 ) );
  TEST_ASSERT_EQUAL_UINT32( 2, halHostBoard()->i2cRecovers );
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

static bool anyAddr( uint8_t t_addr ) {

  (void)t_addr;
  return true;
}

static bool notMux( uint8_t t_addr ) { return 0x70 != t_addr; }

static void test_scan( void ) {

  scan_t s = { 0 };
  TEST_ASSERT_TRUE( fakeI2cAdd( -1, 0x44, fakeRegsXfer, &s_main ) );
  TEST_ASSERT_TRUE( fakeI2cAdd( 1, 0x29, fakeRegsXfer, &s_ch1 ) );
  TEST_ASSERT_TRUE( fakeI2cAdd( 3, 0x29, fakeRegsXfer, &s_ch3 ) );
  // no multiplexer plugged in or configured: only the main segment
  i2cbusConfigure( 400000, -1 );
  TEST_ASSERT_EQUAL_INT( -1, i2cbusScan( anyAddr, onFound, &s ) );
  TEST_ASSERT_EQUAL_INT( 1, s.n );
  TEST_ASSERT_EQUAL_HEX8( 0x44, s.addr[0] );
  // with a multiplexer: the main segment once (channel -1, the multiplexer included), then each channel
  memset( &s, 0, sizeof s );
  fakeI2cSetMux( 0x70 );
  i2cbusConfigure( 400000, 0x70 );
  TEST_ASSERT_EQUAL_INT( 0x70, i2cbusScan( anyAddr, onFound, &s ) );
  i2cbusScanDone();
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
  i2cbusScan( anyAddr, onFound, &s );
  i2cbusScanDone();
  TEST_ASSERT_EQUAL_INT( 3, s.n );
}

static void test_scan_finds_an_undeclared_multiplexer( void ) {

  scan_t s = { 0 };
  TEST_ASSERT_TRUE( fakeI2cAdd( -1, 0x44, fakeRegsXfer, &s_main ) );
  TEST_ASSERT_TRUE( fakeI2cAdd( 1, 0x29, fakeRegsXfer, &s_ch1 ) );
  TEST_ASSERT_TRUE( fakeI2cAdd( -1, 0x71, fakeRegsXfer, &s_ch3 ) );  // something else that answers at 0x71
  fakeI2cSetMux( 0x70 );
  i2cbusConfigure( 400000, -1 );
  TEST_ASSERT_FALSE( i2cbusIsMux( 0x71 ) );
  TEST_ASSERT_EQUAL_INT( 0x70, i2cbusScan( anyAddr, onFound, &s ) );
  TEST_ASSERT_EQUAL_INT( 4, s.n );  // 0x44, 0x70, 0x71, then 0x29 behind channel 1
  TEST_ASSERT_EQUAL_INT( 1, s.ch[3] );
  TEST_ASSERT_EQUAL_HEX8( 0x29, s.addr[3] );
  // until the scan is done its channels serve detect sequences, and every transaction closes the channel again
  uint8_t r = 0;
  TEST_ASSERT_EQUAL( ERR_OK, i2cbusXfer( 1, 0x29, NULL, 0, &r, 1 ) );
  TEST_ASSERT_EQUAL( ERR_NACK, i2cbusXfer( -1, 0x29, NULL, 0, NULL, 0 ) );
  i2cbusScanDone();
  TEST_ASSERT_EQUAL( ERR_BAD_ARGS, i2cbusXfer( 1, 0x29, NULL, 0, NULL, 0 ) );
  // an address the caller protects (a running module's device) is never written to find out
  memset( &s, 0, sizeof s );
  TEST_ASSERT_EQUAL_INT( -1, i2cbusScan( notMux, onFound, &s ) );
  i2cbusScanDone();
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
  RUN_TEST( test_segment_selected_before_every_transaction );
  RUN_TEST( test_main_segment_cuts_off_the_channels );
  RUN_TEST( test_missing_multiplexer_keeps_the_main_segment );
  RUN_TEST( test_failed_channel_off_fails_the_transaction );
  RUN_TEST( test_stuck_bus_recovers );
  RUN_TEST( test_scan );
  RUN_TEST( test_scan_finds_an_undeclared_multiplexer );
  RUN_TEST( test_timing );
  return UNITY_END();
}
