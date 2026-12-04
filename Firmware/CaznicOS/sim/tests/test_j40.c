// test_j40.c – SPI and UART on J40 (proposal §2, M21) below the link: the spibus and uartport services on the host
// HAL, the op interpreter's SPI and UART paths through them (D/C levels, half and full duplex, chip select, pixel
// data in pages and as RGB565 rows, sending, receiving with timeouts and end bytes), the loader's bus rules, the
// timing analysis and the resource conflicts of the J40 pins.
#include <math.h>
#include <string.h>

#include "base/hexbytes.h"
#include "base/mem.h"
#include "driver/drv_exec.h"
#include "driver/drv_load.h"
#include "graph/resources.h"
#include "graph_env.h"
#include "hal_host.h"
#include "services/spibus.h"
#include "services/uartport.h"
#include "test_env.h"
#include "unity.h"

#define HS "'driver':1,'id':'tt','version':'1.0.0','name':'T','summary':'S','category':'sensor',"

enum { kMaxRec = 160, kRecBytes = 512 };

typedef struct {
  hal_spi_dev_t dev;
  uint8_t       tx[kRecBytes];
  size_t        n;
} spi_rec_t;

static spi_rec_t s_spi[kMaxRec];
static int       s_spiN;
static uint8_t   s_spiAnswer[8][64];  // queued answers, clocked in from the first byte of the transaction
static int       s_spiAnswerN, s_spiAnswerAt;
static err_t     s_spiFail;  // what the next transactions return

static uint8_t s_uartSent[256];
static size_t  s_uartSentN;
static uint8_t s_uartReply[64];  // what the UART device sends after each write
static size_t  s_uartReplyN;

typedef struct {
  drv_model_t * m;
  drv_inst_t    inst;
  double        nums[40];
  uint8_t       bufs[kDrvMaxBufBytes];
  uint16_t      lens[kDrvMaxBufs];
  uint8_t       fb[2560];
  drv_bus_t     bus;
  node_err_t    err;
} bench_t;

static bench_t B;

static err_t spiHook( const hal_spi_dev_t * t_dev, const uint8_t * t_tx, uint8_t * t_rx, size_t t_n ) {

  if ( s_spiN < kMaxRec ) {

    spi_rec_t * r = &s_spi[s_spiN++];
    r->dev        = *t_dev;
    r->n          = t_n;
    memcpy( r->tx, t_tx, t_n < kRecBytes ? t_n : kRecBytes );
  }
  if ( t_rx && s_spiAnswerAt < s_spiAnswerN ) {

    memcpy( t_rx, s_spiAnswer[s_spiAnswerAt++], t_n < 64 ? t_n : 64 );
  }
  return s_spiFail;
}

static void uartHook( const uint8_t * t_buf, size_t t_n ) {

  memcpy( s_uartSent + s_uartSentN, t_buf, t_n );
  s_uartSentN += t_n;
  halHostUartFeed( s_uartReply, s_uartReplyN );
}

static size_t hex( const char * t_hex, uint8_t * t_out, size_t t_max ) {

  size_t n = 0;
  TEST_ASSERT_TRUE( hexParse( t_hex, t_out, NULL, t_max, &n ) );
  return n;
}

static void spiAnswer( const char * t_hex ) { hex( t_hex, s_spiAnswer[s_spiAnswerN++], 64 ); }

static void uartReply( const char * t_hex ) { s_uartReplyN = hex( t_hex, s_uartReply, sizeof s_uartReply ); }

void setUp( void ) {

  testEnvBase();
  spibusInit();
  uartportInit();
  halHostSetSpi( spiHook );
  halHostSetUart( uartHook );
  memset( &B, 0, sizeof B );
  s_spiN = s_spiAnswerN = s_spiAnswerAt = 0;
  s_spiFail                             = ERR_OK;
  s_uartSentN = s_uartReplyN = 0;
}

void tearDown( void ) {

  uartportClose();
  halHostSetSpi( NULL );
  halHostSetUart( NULL );
  drvModelFree( B.m );
  B.m = NULL;
}

// Loads a driver and binds it to the real J40 bus (chip select t_cs for SPI).
static void openDrv( const char * t_json, uint8_t t_cs ) {

  char *     text = graphEnvJson( t_json );
  problem_t  items[4];
  problems_t p;
  problemsInit( &p, items, 4 );
  err_t err = drvLoad( text, strlen( text ), false, &B.m, &p );
  memFree( text );
  TEST_ASSERT_EQUAL_MESSAGE( ERR_OK, err, p.count ? items[0].msg : "?" );
  B.inst = ( drv_inst_t ){ .m = B.m, .nums = B.nums, .bufs = B.bufs, .bufLens = B.lens, .fb = B.m->isDisplay ? B.fb : NULL };
  drvBusFor( &B.bus, B.m, -1, t_cs );
  drvInstReset( &B.inst );
}

// Loads a driver that must be refused; the first problem's path and message must contain the given texts.
static void refused( const char * t_json, const char * t_path, const char * t_msg ) {

  char *        text = graphEnvJson( t_json );
  problem_t     items[4];
  problems_t    p;
  drv_model_t * m = NULL;
  problemsInit( &p, items, 4 );
  err_t err = drvLoad( text, strlen( text ), false, &m, &p );
  memFree( text );
  drvModelFree( m );
  TEST_ASSERT_NOT_EQUAL_MESSAGE( ERR_OK, err, t_json );
  TEST_ASSERT_TRUE( p.count > 0 );
  TEST_ASSERT_EQUAL_STRING_MESSAGE( t_path, items[0].path, items[0].msg );
  TEST_ASSERT_NOT_NULL_MESSAGE( strstr( items[0].msg, t_msg ), items[0].msg );
}

static err_t run( uint16_t t_seq ) { return drvExecRun( &B.inst, t_seq, &B.bus, &B.err ); }

static double out( uint8_t t_k ) { return B.nums[B.m->outBase + t_k]; }

static void expectSpi( int t_k, int t_dc, const char * t_hex ) {

  uint8_t want[kRecBytes];
  size_t  n = hex( t_hex, want, sizeof want );
  TEST_ASSERT_TRUE_MESSAGE( t_k < s_spiN, "transaction missing" );
  TEST_ASSERT_EQUAL_INT8( t_dc, s_spi[t_k].dev.dc );
  TEST_ASSERT_EQUAL_size_t( n, s_spi[t_k].n );
  TEST_ASSERT_EQUAL_HEX8_ARRAY( want, s_spi[t_k].tx, n );
}

// ---------------------------------------------------------------- services

static void test_spibus_checks_settings( void ) {

  uint8_t      tx[2] = { 1, 2 }, rx[2];
  spibus_dev_t dev   = { .hz = 1000000, .mode = 3, .cs = SPIBUS_CS_IO2, .dc = -1 };
  TEST_ASSERT_EQUAL( ERR_OK, spibusXfer( &dev, tx, rx, 2 ) );
  TEST_ASSERT_EQUAL_UINT32( 1000000, s_spi[0].dev.hz );
  TEST_ASSERT_EQUAL_UINT8( 3, s_spi[0].dev.mode );
  TEST_ASSERT_EQUAL_UINT8( HAL_SPI_CS_IO2, s_spi[0].dev.cs );
  dev.dc = 0;  // IO2 cannot be chip select and D/C at once
  TEST_ASSERT_EQUAL( ERR_BAD_ARGS, spibusXfer( &dev, tx, rx, 2 ) );
  dev = ( spibus_dev_t ){ .hz = kSpiMinHz - 1, .cs = SPIBUS_CS_IO10, .dc = -1 };
  TEST_ASSERT_EQUAL( ERR_BAD_ARGS, spibusXfer( &dev, tx, rx, 2 ) );
  dev.hz = kSpiMaxHz + 1;
  TEST_ASSERT_EQUAL( ERR_BAD_ARGS, spibusXfer( &dev, tx, rx, 2 ) );
  dev = ( spibus_dev_t ){ .hz = kSpiMaxHz, .mode = 4, .dc = -1 };
  TEST_ASSERT_EQUAL( ERR_BAD_ARGS, spibusXfer( &dev, tx, rx, 2 ) );
  TEST_ASSERT_EQUAL_INT( 1, s_spiN );
  TEST_ASSERT_EQUAL_UINT32( 0, spibusErrors() );  // refused settings are the caller's mistake, not the bus's
  s_spiFail = ERR_TIMEOUT;
  dev       = ( spibus_dev_t ){ .hz = kSpiMaxHz, .dc = 1 };
  TEST_ASSERT_EQUAL( ERR_TIMEOUT, spibusXfer( &dev, tx, NULL, 2 ) );
  TEST_ASSERT_EQUAL_UINT32( 1, spibusErrors() );
  // release only frees a bus that was used
  spibusRelease();
  spibusRelease();
  TEST_ASSERT_EQUAL_UINT32( 1, halHostBoard()->spiReleases );
}

static void test_uartport_open_send_receive( void ) {

  uartport_cfg_t c = { 0 };
  TEST_ASSERT_TRUE( uartportParseFormat( "8N1", &c ) );
  TEST_ASSERT_TRUE( uartportParseFormat( "7E2", &c ) );
  TEST_ASSERT_EQUAL_UINT8( 7, c.dataBits );
  TEST_ASSERT_EQUAL_CHAR( 'E', c.parity );
  TEST_ASSERT_EQUAL_UINT8( 2, c.stopBits );
  TEST_ASSERT_FALSE( uartportParseFormat( "9N1", &c ) );
  TEST_ASSERT_FALSE( uartportParseFormat( "8X1", &c ) );
  TEST_ASSERT_FALSE( uartportParseFormat( "8N3", &c ) );
  TEST_ASSERT_FALSE( uartportParseFormat( "8N", &c ) );
  TEST_ASSERT_FALSE( uartportParseFormat( "8N11", &c ) );
  TEST_ASSERT_TRUE( uartportParseFormat( "8N1", &c ) );
  c.baud = kUartMinBaud - 1;
  TEST_ASSERT_EQUAL( ERR_BAD_ARGS, uartportOpen( &c ) );
  c.baud = 9600;
  TEST_ASSERT_EQUAL_UINT32( 1042, uartportByteUs( &c ) );  // 10 bits at 9600 baud
  // closed: nothing goes out, nothing comes in
  uint8_t b[16];
  size_t  got = 99;
  TEST_ASSERT_EQUAL( ERR_BUS, uartportWrite( b, 1 ) );
  TEST_ASSERT_EQUAL( ERR_BUS, uartportRead( b, 1, -1, 1000, &got ) );
  TEST_ASSERT_EQUAL_size_t( 0, got );
  // open, the same settings again (no reconfiguration), then other ones
  TEST_ASSERT_EQUAL( ERR_OK, uartportOpen( &c ) );
  TEST_ASSERT_TRUE( halHostBoard()->j40UartOpen );
  TEST_ASSERT_EQUAL( ERR_OK, uartportOpen( &c ) );
  TEST_ASSERT_EQUAL_UINT32( 1, halHostBoard()->j40UartOpens );
  c.baud = 115200;
  TEST_ASSERT_EQUAL( ERR_OK, uartportOpen( &c ) );
  TEST_ASSERT_EQUAL_UINT32( 2, halHostBoard()->j40UartOpens );
  TEST_ASSERT_EQUAL_UINT32( 115200, halHostBoard()->j40Uart.baud );
  // send; the device answers with a line and more
  uartReply( "4F 4B 0D 0A 42" );
  uint64_t t0 = halNowUs();
  TEST_ASSERT_EQUAL( ERR_OK, uartportWrite( (const uint8_t *)"AT\r\n", 4 ) );
  TEST_ASSERT_TRUE( halNowUs() - t0 >= 4 * 86 );  // the bytes take their time on the wire
  TEST_ASSERT_EQUAL_MEMORY( "AT\r\n", s_uartSent, 4 );
  TEST_ASSERT_EQUAL( ERR_OK, uartportRead( b, sizeof b, 0x0A, 50000, &got ) );
  TEST_ASSERT_EQUAL_size_t( 4, got );  // up to and with the end byte; the rest stays
  TEST_ASSERT_EQUAL( ERR_OK, uartportRead( b, 1, -1, 50000, &got ) );
  TEST_ASSERT_EQUAL_HEX8( 0x42, b[0] );
  // nothing more: a timeout on the virtual clock
  t0 = halNowUs();
  TEST_ASSERT_EQUAL( ERR_TIMEOUT, uartportRead( b, 4, -1, 30000, &got ) );
  TEST_ASSERT_EQUAL_size_t( 0, got );
  TEST_ASSERT_TRUE( halNowUs() - t0 >= 30000 );
  // part of an answer
  halHostUartFeed( (const uint8_t *)"\x01\x02", 2 );
  TEST_ASSERT_EQUAL( ERR_TIMEOUT, uartportRead( b, 4, -1, 5000, &got ) );
  TEST_ASSERT_EQUAL_size_t( 2, got );
  // flushing drops what came
  halHostUartFeed( (const uint8_t *)"\x01\x02\x03", 3 );
  uartportFlush();
  TEST_ASSERT_EQUAL( ERR_TIMEOUT, uartportRead( b, 1, -1, 2000, &got ) );
  uartportClose();
  TEST_ASSERT_FALSE( uartportIsOpen() );
  TEST_ASSERT_FALSE( halHostBoard()->j40UartOpen );
}

// ---------------------------------------------------------------- the interpreter on SPI

static void test_spi_write_read_and_duplex( void ) {

  openDrv( "{" HS "'spi':{'hz':2000000,'mode':1,'cs':'io2'},"
           "'outputs':[{'id':'a','name':'A','type':'num'},{'id':'b','name':'B','type':'num'},{'id':'c','name':'C','type':'num'}],"
           "'init':[{'w':'06'},{'writes':['01 02','03']}],"
           "'poll':{'every_ms':100,'ops':[{'w':'9F','r':3,'to':'id'},{'r':2,'to':'s'},{'x':'80 {7} 00','to':'d'},"
           "{'set':{'a':'u24be(id,0)','b':'u16be(s,0)','c':'u8(d,1) * 256 + len(d)'}}]}}",
           1 );
  TEST_ASSERT_EQUAL( ERR_OK, run( DRV_SEQ_INIT ) );
  TEST_ASSERT_EQUAL_INT( 3, s_spiN );
  expectSpi( 0, -1, "06" ), expectSpi( 1, -1, "01 02" ), expectSpi( 2, -1, "03" );
  TEST_ASSERT_EQUAL_UINT8( HAL_SPI_CS_IO2, s_spi[0].dev.cs );  // the node's chip select
  TEST_ASSERT_EQUAL_UINT32( 2000000, s_spi[0].dev.hz );
  TEST_ASSERT_EQUAL_UINT8( 1, s_spi[0].dev.mode );
  s_spiN = 0;
  spiAnswer( "FF 12 34 56" );  // half duplex: what came in while 9F went out is dropped
  spiAnswer( "BE EF" );
  spiAnswer( "00 AB 00" );
  TEST_ASSERT_EQUAL( ERR_OK, run( DRV_SEQ_POLL ) );
  expectSpi( 0, -1, "9F 00 00 00" );  // zeros go out while reading
  expectSpi( 1, -1, "00 00" );
  expectSpi( 2, -1, "80 07 00" );
  TEST_ASSERT_EQUAL_DOUBLE( 0x123456, out( 0 ) );
  TEST_ASSERT_EQUAL_DOUBLE( 0xBEEF, out( 1 ) );
  TEST_ASSERT_EQUAL_DOUBLE( 0xAB * 256 + 3, out( 2 ) );
}

static void test_spi_dc_levels_and_pages( void ) {

  openDrv( "{" HS "'category':'display','spi':{'hz':8000000,'dc':'io2'},"
           "'display':{'width':16,'height':16,'flush':[{'w':'21 00 0F','dc':0},{'fb':{'chunk':6}}]},"
           "'init':[{'w':'AE'},{'w':'01 02','dc':1},{'writes':['A0','A1'],'dc':1}],"
           "'seq':{'pages':[{'fb_pages':{'cmd':'{0xB0 + page}'}}]}}",
           1 );
  TEST_ASSERT_EQUAL( ERR_OK, run( DRV_SEQ_INIT ) );
  expectSpi( 0, 0, "AE" ), expectSpi( 1, 1, "01 02" ), expectSpi( 2, 1, "A0" ), expectSpi( 3, 1, "A1" );
  TEST_ASSERT_EQUAL_UINT8( HAL_SPI_CS_IO10, s_spi[0].dev.cs );  // with D/C on IO2 the chip select is IO10
  for ( int k = 0; k < 32; ++k ) {

    B.fb[k] = (uint8_t)k;
  }
  s_spiN = 0;
  TEST_ASSERT_EQUAL( ERR_OK, run( DRV_SEQ_FLUSH ) );
  TEST_ASSERT_EQUAL_INT( 1 + 6, s_spiN );  // the command, then 32 bytes in chunks of 6
  expectSpi( 0, 0, "21 00 0F" );
  expectSpi( 1, 1, "00 01 02 03 04 05" );
  expectSpi( 6, 1, "1E 1F" );
  s_spiN = 0;
  TEST_ASSERT_EQUAL( ERR_OK, run( DRV_SEQ_NAMED ) );
  TEST_ASSERT_EQUAL_INT( 4, s_spiN );  // per page: the command with D/C low, the page with D/C high
  expectSpi( 0, 0, "B0" );
  TEST_ASSERT_EQUAL_INT8( 1, s_spi[1].dev.dc );
  TEST_ASSERT_EQUAL_size_t( 16, s_spi[1].n );
  expectSpi( 2, 0, "B1" );
  TEST_ASSERT_EQUAL_HEX8( 16, s_spi[3].tx[0] );
}

static void test_spi_rgb565_rows( void ) {

  openDrv( "{" HS "'category':'display','spi':{'hz':12000000,'dc':'io2'},"
           "'display':{'width':8,'height':16,'layout':'rgb565','fg':'#FF0000','bg':'#0000FF',"
           "'flush':[{'w':'2C'},{'fb':{}}]},'init':[]}",
           0 );
  B.fb[0] = 0x01;  // pixel (0, 0)
  B.fb[7] = 0x80;  // pixel (7, 7)
  B.fb[8] = 0x02;  // pixel (0, 9): page 1, bit 1
  TEST_ASSERT_EQUAL( ERR_OK, run( DRV_SEQ_FLUSH ) );
  TEST_ASSERT_EQUAL_INT( 1 + 16, s_spiN );  // the command, then one transaction per row
  expectSpi( 0, 0, "2C" );
  expectSpi( 1, 1, "F8 00 00 1F 00 1F 00 1F 00 1F 00 1F 00 1F 00 1F" );
  expectSpi( 2, 1, "00 1F 00 1F 00 1F 00 1F 00 1F 00 1F 00 1F 00 1F" );
  expectSpi( 8, 1, "00 1F 00 1F 00 1F 00 1F 00 1F 00 1F 00 1F F8 00" );
  expectSpi( 10, 1, "F8 00 00 1F 00 1F 00 1F 00 1F 00 1F 00 1F 00 1F" );
}

// ---------------------------------------------------------------- the interpreter on the UART

static void test_uart_send_and_receive( void ) {

  openDrv( "{" HS "'uart':{'baud':9600},'outputs':[{'id':'a','name':'A','type':'num'},{'id':'n','name':'N','type':'num'}],"
           "'init':[],'poll':{'every_ms':1000,'ops':[{'rx_flush':true},{'tx':'FF 01 {0x86}'},{'rx':4,'to':'r','timeout_ms':20},"
           "{'rx_until':'0A','max':16,'to':'s'},{'set':{'a':'u32be(r,0)','n':'len(s)'}}]}}",
           0 );
  TEST_ASSERT_EQUAL( ERR_OK, drvUartOpen( B.m ) );
  TEST_ASSERT_EQUAL_UINT32( 9600, halHostBoard()->j40Uart.baud );
  TEST_ASSERT_EQUAL_CHAR( 'N', halHostBoard()->j40Uart.parity );
  halHostUartFeed( (const uint8_t *)"\xEE\xEE", 2 );  // stale bytes, flushed first
  uartReply( "AA BB CC DD 31 32 0A 99" );
  TEST_ASSERT_EQUAL( ERR_OK, run( DRV_SEQ_POLL ) );
  TEST_ASSERT_EQUAL_size_t( 3, s_uartSentN );
  TEST_ASSERT_EQUAL_HEX8( 0x86, s_uartSent[2] );
  TEST_ASSERT_EQUAL_DOUBLE( 0xAABBCCDD, out( 0 ) );
  TEST_ASSERT_EQUAL_DOUBLE( 3, out( 1 ) );
  // a short answer times out with what came
  uartReply( "AA BB" );
  TEST_ASSERT_EQUAL( ERR_TIMEOUT, run( DRV_SEQ_POLL ) );
  TEST_ASSERT_EQUAL_STRING( "poll/2", B.err.op );
  TEST_ASSERT_EQUAL_STRING( "no answer within 20 ms (2 of 4 bytes came)", B.err.msg );
  // no end byte
  uartReply( "AA BB CC DD 31 32" );
  TEST_ASSERT_EQUAL( ERR_TIMEOUT, run( DRV_SEQ_POLL ) );
  TEST_ASSERT_EQUAL_STRING( "poll/3", B.err.op );
  TEST_ASSERT_NOT_NULL_MESSAGE( strstr( B.err.msg, "no end byte 0A within 100 ms" ), B.err.msg );
  // closed port
  uartportClose();
  TEST_ASSERT_EQUAL( ERR_BUS, run( DRV_SEQ_POLL ) );
  TEST_ASSERT_EQUAL_STRING( "the J40 UART is not open", B.err.msg );
}

static void test_uart_open_follows_driver_settings( void ) {

  openDrv( "{" HS "'uart':{'baud':19200,'format':'8E1','rs485':true},'init':[]}", 0 );
  TEST_ASSERT_EQUAL( ERR_OK, drvUartOpen( B.m ) );
  TEST_ASSERT_EQUAL_UINT32( 19200, halHostBoard()->j40Uart.baud );
  TEST_ASSERT_EQUAL_CHAR( 'E', halHostBoard()->j40Uart.parity );
  TEST_ASSERT_TRUE( halHostBoard()->j40Uart.rs485 );
}

// ---------------------------------------------------------------- the loader's bus rules

static void test_bus_rules( void ) {

  refused( "{" HS "'init':[]}", "/i2c", "needs its bus" );
  refused( "{" HS "'i2c':{'addr':['0x10']},'spi':{},'init':[]}", "", "one bus" );
  refused( "{" HS "'uart':{},'init':[]}", "/uart/baud", "baud is required" );
  refused( "{" HS "'uart':{'baud':9600,'format':'8N3'},'init':[]}", "/uart/format", "data bits, parity, stop bits" );
  refused( "{" HS "'uart':{'baud':9600,'port':'j61'},'init':[]}", "/uart/port", "j40" );
  refused( "{" HS "'uart':{'baud':9600,'flow':true},'init':[]}", "/uart", "flow" );
  refused( "{" HS "'spi':{'hz':50000},'init':[]}", "/spi/hz", "hz must be" );
  refused( "{" HS "'spi':{'mode':4},'init':[]}", "/spi/mode", "mode is" );
  refused( "{" HS "'spi':{'dc':'io10'},'init':[]}", "/spi/dc", "io2" );
  refused( "{" HS "'spi':{'cs':'io2','dc':'io2'},'init':[]}", "/spi", "both" );
  // ops by bus
  refused( "{" HS "'i2c':{'addr':['0x10']},'init':[{'x':'01','to':'d'}]}", "/init/0", "not an op of I2C drivers" );
  refused( "{" HS "'spi':{},'init':[{'tx':'01'}]}", "/init/0", "not an op of SPI drivers" );
  refused( "{" HS "'uart':{'baud':9600},'init':[{'w':'01'}]}", "/init/0", "not an op of UART drivers" );
  refused( "{" HS "'spi':{},'init':[{'w':'01','dc':1}]}", "/init/0", "D/C line" );
  refused( "{" HS "'i2c':{'addr':['0x10']},'init':[{'w':'01','dc':1}]}", "/init/0", "D/C line" );
  refused( "{" HS "'spi':{},'init':[{'w':'01','at':'0x0C'}]}", "/init/0", "at" );
  refused( "{" HS "'uart':{'baud':9600},'init':[{'rx':200,'to':'d'}]}", "/init/0", "" );
  refused( "{" HS "'uart':{'baud':9600},'init':[{'rx_flush':false}]}", "/init/0", "" );
  // displays
  refused( "{" HS "'category':'display','i2c':{'addr':['0x3C']},'display':{'width':8,'height':8,'layout':'rgb565',"
           "'flush':[{'fb':{'prefix':'40','chunk':8}}]},'init':[]}",
           "/display/layout", "rgb565 is for SPI displays" );
  refused( "{" HS "'category':'display','spi':{},'display':{'width':8,'height':8,'flush':[{'fb':{}}]},'init':[]}", "/display/flush/0",
           "D/C line" );
  refused( "{" HS "'category':'display','spi':{'dc':'io2'},'display':{'width':8,'height':8,'fg':'#FFFFFF','flush':[{'fb':{}}]},'init':[]}",
           "/display", "fg and bg" );
  refused( "{" HS "'category':'display','spi':{'dc':'io2'},'display':{'width':8,'height':8,'flush':[{'fb':{'prefix':'40'}}]},'init':[]}",
           "/display/flush/0", "no prefix" );
}

// The analysis counts the clock, the bytes and the waits: a long receive timeout does not fit a poll's budget.
static void test_timing_budgets( void ) {

  refused( "{" HS "'uart':{'baud':9600},'init':[],'poll':{'every_ms':1000,'ops':[{'rx':4,'to':'r','timeout_ms':400}]}}",
           "/poll/ops", "receive timeouts count in full" );
  openDrv( "{" HS "'uart':{'baud':9600},'init':[],'poll':{'every_ms':1000,'ops':[{'tx':'01 02'},{'rx':4,'to':'r','timeout_ms':100}]}}", 0 );
  drvModelFree( B.m );
  // a full 160×128 colour frame at 12 MHz fits the flush budget, at 1 MHz it does not
  refused( "{" HS "'category':'display','spi':{'hz':1000000,'dc':'io2'},'display':{'width':160,'height':128,'layout':'rgb565',"
           "'flush':[{'fb':{}}]},'init':[]}",
           "/display/flush", "" );
  openDrv( "{" HS "'category':'display','spi':{'hz':12000000,'dc':'io2'},'display':{'width':160,'height':128,'layout':'rgb565',"
           "'flush':[{'fb':{}}]},'init':[]}",
           0 );
}

// ---------------------------------------------------------------- resources

static void test_j40_resource_conflicts( void ) {

  TEST_ASSERT_TRUE( resourceConflict( "spi:cs:io10", "spi:cs:io10" ) );
  TEST_ASSERT_FALSE( resourceConflict( "spi:cs:io10", "spi:cs:io2" ) );
  TEST_ASSERT_TRUE( resourceConflict( "spi:cs:io2", "pin:io2" ) );
  TEST_ASSERT_TRUE( resourceConflict( "pin:io2", "spi:cs:io2" ) );
  TEST_ASSERT_FALSE( resourceConflict( "spi:cs:io10", "pin:io2" ) );
  TEST_ASSERT_TRUE( resourceConflict( "uart:j40", "uart:j40" ) );
  TEST_ASSERT_FALSE( resourceConflict( "uart:j40", "spi:cs:io10" ) );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_spibus_checks_settings );
  RUN_TEST( test_uartport_open_send_receive );
  RUN_TEST( test_spi_write_read_and_duplex );
  RUN_TEST( test_spi_dc_levels_and_pages );
  RUN_TEST( test_spi_rgb565_rows );
  RUN_TEST( test_uart_send_and_receive );
  RUN_TEST( test_uart_open_follows_driver_settings );
  RUN_TEST( test_bus_rules );
  RUN_TEST( test_timing_budgets );
  RUN_TEST( test_j40_resource_conflicts );
  return UNITY_END();
}
