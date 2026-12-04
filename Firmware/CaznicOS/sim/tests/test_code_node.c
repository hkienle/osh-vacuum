// test_code_node.c – Code blocks in the running graph (M23 contract §2.5, §2.10): pending hooks, the hold (also during
// a pending start), the §2.5 hold table, drv_safe, retiring a busy node, traps and budgets with their 5 s retry and
// the stop after three, logic one tick behind, stores across reloads and reboots, and the validation limits.
// Every scheduling case runs twice: with jobs inline (simulator) and queued, stepped by hand as the drvvm task would.
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "base/mem.h"
#include "caznic_driver.h"
#include "code_env.h"
#include "driver/drv_code.h"
#include "driver/drv_coderun.h"
#include "driver/drv_load.h"
#include "driver/drv_registry.h"
#include "driver/drv_work.h"
#include "fake_i2c.h"
#include "graph/iosched.h"
#include "graph/runtime.h"
#include "graph_env.h"
#include "hal_host.h"
#include "services/i2cbus.h"
#include "services/kvstore.h"
#include "services/safety.h"
#include "services/spibus.h"
#include "services/uartport.h"
#include "test_env.h"
#include "unity.h"

#define HEAD   "{'caznic':1,'id':'t','name':'T',"
#define FLAP   HEAD "'nodes':[{'id':'f','type':'drv:t_flap'}],'links':[]}"
#define TRAP   HEAD "'nodes':[{'id':'p','type':'drv:t_trap'}],'links':[]}"
#define STORE  HEAD "'nodes':[{'id':'c','type':'drv:t_store'}],'links':[]}"
#define SUM    HEAD "'nodes':[{'id':'s','type':'drv:t_sum'}],'links':[]}"
#define EMPTY  HEAD "'nodes':[],'links':[]}"

static fake_regs_t s_dev;
static uint64_t    s_nextTickUs;
static bool        s_queued;

void setUp( void ) {

  char root[48];
  graphEnvSetUp();
  snprintf( root, sizeof root, "fs-codenode-%ld", (long)getpid() );
  halHostSetFsRoot( root );
  halFsFormat();
  halHostBoard()->rails[RAIL_3V3_EXT] = true;
  fakeI2cReset();
  i2cbusInit();
  spibusInit();
  uartportInit();
  ioschedReset();
  drvRegistryInit();
  safetyInit();
  safetyBootDone();
  codeEnvSetUp();
  drvWorkInit( false, false );
  kvstoreInit();
  codeEnvRegister( "t_flap" );
  codeEnvRegister( "t_trap" );
  codeEnvRegister( "t_store" );
  codeEnvRegister( "t_sum" );
  memset( &s_dev, 0, sizeof s_dev );
  TEST_ASSERT_TRUE( fakeI2cAdd( -1, 0x40, fakeRegsXfer, &s_dev ) );
  s_nextTickUs = halNowUs();
}

void tearDown( void ) {

  halHostSetI2c( NULL );
  drvWorkInit( false, false );  // forgets jobs a failed test left queued
  drvCodeReset();
  kvstoreInit();
  graphEnvTearDown();
  codeEnvTearDown();
  drvRegistryInit();
  safetyInit();
  halHostDropFs();
}

// One io step; queued mode: then the drvvm task's step, so results arrive at the next io step.
static void ioRound( void ) {

  ioschedStep();
  if ( s_queued ) {

    drvWorkStep();
  }
}

static void runMs( uint32_t t_ms ) {

  uint64_t end = halNowUs() + (uint64_t)t_ms * 1000u;
  while ( halNowUs() < end ) {

    if ( halNowUs() >= s_nextTickUs ) {

      graphEnvTicks( 1 );
      s_nextTickUs += 10000;
    }
    ioRound();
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

// Writes to 0x40 since the last fakeI2cLogClear, as "w 00 20; w FD 10" (reads, write-reads and probes left out).
static const char * logText( void ) {

  static char out[512];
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

static void load( const char * t_json ) {

  graphEnvLoad( t_json );
  s_nextTickUs = halNowUs() + 10000;
}

static void start( const char * t_json ) {

  load( t_json );
  runMs( 100 );
}

static void startFlap( void ) {

  s_dev.regs[0x07] = 0x2A;
  start( FLAP );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "f" )->status );
  TEST_ASSERT_EQUAL_HEX8( 0x20, s_dev.regs[0x00] );
  TEST_ASSERT_EQUAL_HEX8( 5, s_dev.regs[0x06] );
  GRAPH_EXPECT( "f.at", "42" );
  GRAPH_EXPECT( "f.armed", "true" );
}

// Queued mode: runs io steps (no ticks, no drvvm steps) until the node waits for t_busy with its job still queued.
static void untilBusy( const char * t_id, uint8_t t_busy ) {

  for ( int k = 0; k < 100 && !( t_busy == node( t_id )->ioBusy && drvWorkPending() ); ++k ) {

    halHostAdvanceUs( 10000 );
    ioschedStep();
  }
  TEST_ASSERT_EQUAL_UINT8( t_busy, node( t_id )->ioBusy );
}

// Io steps without time passing: a job that moved the clock (cz_delay_us) has its result picked up.
static void settle( void ) {

  ioRound();
  ioRound();
}

#define BOTH( t_name )                                                                                           \
  static void test_##t_name##_inline( void ) {                                                                   \
                                                                                                                 \
    s_queued = false;                                                                                            \
    drvWorkSetQueued( false );                                                                                   \
    t_name();                                                                                                    \
  }                                                                                                              \
  static void test_##t_name##_queued( void ) {                                                                   \
                                                                                                                 \
    s_queued = true;                                                                                             \
    drvWorkSetQueued( true );                                                                                    \
    t_name();                                                                                                    \
  }

// ---------------------------------------------------------------- pending hooks

static void pending_start_then_run( void ) {

  s_dev.regs[0x07] = 0x2A;
  load( FLAP );
  ioschedStep();  // the start hook: runs inline, or posts its job
  if ( s_queued ) {

    TEST_ASSERT_EQUAL_UINT8( IO_BUSY_START, node( "f" )->ioBusy );
    TEST_ASSERT_EQUAL_UINT8( NODE_INIT, node( "f" )->status );
    TEST_ASSERT_EQUAL_STRING( "", logText() );  // nothing ran yet
    TEST_ASSERT_EQUAL_size_t( 1, drvWorkPending() );
    halHostAdvanceUs( 10000 );
    ioschedStep();  // still waiting: the same hook is asked again, nothing new is posted
    TEST_ASSERT_EQUAL_UINT8( IO_BUSY_START, node( "f" )->ioBusy );
    TEST_ASSERT_EQUAL_size_t( 1, drvWorkPending() );
    drvWorkStep();  // the drvvm task runs drv_init
    TEST_ASSERT_EQUAL_STRING( "w 00 20", logText() );
    TEST_ASSERT_EQUAL_UINT8( NODE_INIT, node( "f" )->status );  // until the io task picks the result up
    ioschedStep();
  }
  TEST_ASSERT_EQUAL_UINT8( IO_BUSY_NONE, node( "f" )->ioBusy );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "f" )->status );
  TEST_ASSERT_EQUAL_HEX8( 0x20, s_dev.regs[0x00] );
  runMs( 100 );
  TEST_ASSERT_EQUAL_STRING( "w 00 20; w 06 05", logText() );  // then the current inputs, once
  GRAPH_EXPECT( "f.at", "42" );
  TEST_ASSERT_EQUAL_INT( 1, g_codeEnv.calls[VM_FN_INIT] );
  TEST_ASSERT_TRUE( g_codeEnv.calls[VM_FN_POLL] >= 3 );
  graphEnvSet( "f.pos", "7" );
  runMs( 50 );
  TEST_ASSERT_EQUAL_HEX8( 7, s_dev.regs[0x06] );
  TEST_ASSERT_EQUAL_INT( 2, g_codeEnv.calls[VM_FN_WRITE] );
}
BOTH( pending_start_then_run )

// ---------------------------------------------------------------- hold

// Queued: STOP comes while drv_init waits in the queue. The host's safe bytes go out at once from the io task, the
// init then runs held (its write is refused), drv_safe follows; the start ends without an error and runs again
// after the release. Inline: the same hold on a running node.
static void hold_during_pending_init_sends_safe_first( void ) {

  if ( s_queued ) {

    load( FLAP );
    ioschedStep();
    TEST_ASSERT_EQUAL_UINT8( IO_BUSY_START, node( "f" )->ioBusy );
    safetyStop();
    halHostAdvanceUs( 10000 );
    ioschedStep();
    TEST_ASSERT_EQUAL_STRING( "w FD 10", logText() );  // before anything of the package ran
    TEST_ASSERT_EQUAL_UINT8( NODE_DISARMED, node( "f" )->status );
    TEST_ASSERT_EQUAL_size_t( 2, drvWorkPending() );  // the start, then drv_safe behind it
    drvWorkStep();
    TEST_ASSERT_EQUAL_STRING( "w FD 10; w FE 01", logText() );  // drv_init's write was refused
    TEST_ASSERT_EQUAL_HEX8( 0, s_dev.regs[0x00] );
    TEST_ASSERT_EQUAL_INT( 1, g_codeEnv.calls[VM_FN_INIT] );
    TEST_ASSERT_EQUAL_INT( 1, g_codeEnv.calls[VM_FN_SAFE] );
    halHostAdvanceUs( 10000 );
    ioschedStep();
    TEST_ASSERT_EQUAL_UINT8( IO_BUSY_NONE, node( "f" )->ioBusy );
    TEST_ASSERT_EQUAL_UINT8( NODE_DISARMED, node( "f" )->status );
    TEST_ASSERT_EQUAL_STRING( "", node( "f" )->ioErr.code );  // a refused start while held is no error
  }
  else {

    startFlap();
    fakeI2cLogClear();
    safetyStop();
    runMs( 20 );
    TEST_ASSERT_EQUAL_UINT8( NODE_DISARMED, node( "f" )->status );
    TEST_ASSERT_EQUAL_STRING( "w FD 10; w FE 01", logText() );
  }
  s_nextTickUs = halNowUs();
  runMs( 1000 );
  TEST_ASSERT_EQUAL_STRING( "w FD 10; w FE 01", logText() );  // sent once; nothing more while held
  fakeI2cLogClear();
  TEST_ASSERT_EQUAL( ERR_OK, safetyReset() );
  runMs( 100 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "f" )->status );
  TEST_ASSERT_EQUAL_STRING( "w 00 20; w 06 05", logText() );  // init again, then the current inputs
}
BOTH( hold_during_pending_init_sends_safe_first )

// Held: register reads go on and stay live, writes wait, a poll that would send ends the polls and invalidates the
// outputs; the release starts the node again with the current inputs.
static void held_sends_refused_reads_live( void ) {

  startFlap();
  safetyStop();
  runMs( 60 );
  TEST_ASSERT_EQUAL_UINT8( NODE_DISARMED, node( "f" )->status );
  s_dev.regs[0x07] = 0x22;
  runMs( 60 );
  GRAPH_EXPECT( "f.at", "34" );
  GRAPH_EXPECT( "f.armed", "false" );
  graphEnvSet( "f.pos", "9" );
  runMs( 100 );
  TEST_ASSERT_EQUAL_HEX8( 5, s_dev.regs[0x06] );  // no write while held
  graphEnvSet( "f.mode", "4" );
  runMs( 60 );
  TEST_ASSERT_EQUAL_HEX8( 0, s_dev.regs[0x09] );  // the poll's write was refused
  GRAPH_EXPECT( "f.at", "null" );
  int polls = g_codeEnv.calls[VM_FN_POLL];
  runMs( 300 );
  TEST_ASSERT_EQUAL_INT( polls, g_codeEnv.calls[VM_FN_POLL] );  // quiet until the hold ends
  graphEnvSet( "f.mode", "0" );
  TEST_ASSERT_EQUAL( ERR_OK, safetyReset() );
  runMs( 100 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "f" )->status );
  TEST_ASSERT_EQUAL_HEX8( 9, s_dev.regs[0x06] );
  GRAPH_EXPECT( "f.armed", "true" );
}
BOTH( held_sends_refused_reads_live )

static void drv_safe_may_send( void ) {

  startFlap();
  fakeI2cLogClear();
  safetyStop();
  halHostAdvanceUs( 10000 );
  ioschedStep();
  TEST_ASSERT_EQUAL_STRING( s_queued ? "w FD 10" : "w FD 10; w FE 01", logText() );
  if ( s_queued ) {

    drvWorkStep();
    TEST_ASSERT_EQUAL_STRING( "w FD 10; w FE 01", logText() );
  }
  TEST_ASSERT_EQUAL_HEX8( 0x01, s_dev.regs[0xFE] );
  TEST_ASSERT_EQUAL_INT( 1, g_codeEnv.calls[VM_FN_SAFE] );
}
BOTH( drv_safe_may_send )

// ---------------------------------------------------------------- the §2.5 table, import by import

static uint32_t s_busOps;

static err_t okXfer( drv_bus_t * t_bus, uint8_t t_addr, bool t_aux, const uint8_t * t_w, size_t t_wn, uint8_t * t_r,
                     size_t t_rn ) {

  (void)t_bus;
  (void)t_addr;
  (void)t_aux;
  (void)t_w;
  (void)t_wn;
  if ( t_r && t_rn ) {

    memset( t_r, 0x5A, t_rn );
  }
  s_busOps++;
  return ERR_OK;
}

static err_t okIo( drv_bus_t * t_bus, drv_io_t * t_io ) {

  (void)t_bus;
  if ( t_io->r && t_io->rn ) {

    memset( t_io->r, 0x5A, t_io->rn );
  }
  t_io->got = t_io->rn;
  s_busOps++;
  return ERR_OK;
}

static size_t okAvailable( drv_bus_t * t_bus ) {

  (void)t_bus;
  return 3;
}

// Runs t_id's poll (or drv_safe) once with the hold on or off and checks every import's result against t_want.
static void tableRun( const char * t_id, vm_fn_t t_fn, bool t_held, const int32_t * t_want, int t_n, uint32_t t_ops ) {

  drv_model_t * m   = codeEnvLoad( t_id, NULL );
  code_run_t *  r   = memCalloc( sizeof *r, MEM_BIG );
  drv_bus_t     bus = { .xfer = okXfer, .io = okIo, .available = okAvailable };
  vm_result_t   res;
  codeRunSetup( r, m, 0x40, -1, 0 );
  r->via  = &bus;
  r->held = t_held;
  TEST_ASSERT_EQUAL( VM_OK, codeRunOpen( r, NULL, 0, &res ) );
  s_busOps = 0;
  TEST_ASSERT_EQUAL( VM_OK, codeRunCall( r, t_fn, &res ) );
  char msg[64];
  snprintf( msg, sizeof msg, "%s %s held %d", t_id, vmFnName( t_fn ), (int)t_held );
  TEST_ASSERT_EQUAL_INT_MESSAGE( t_n, g_codeEnv.opsCount, msg );
  TEST_ASSERT_EQUAL_INT32_ARRAY_MESSAGE( t_want, g_codeEnv.ops, t_n, msg );
  TEST_ASSERT_EQUAL_UINT32_MESSAGE( t_ops, s_busOps, msg );  // a refused import never reaches the bus
  TEST_ASSERT_EQUAL_MESSAGE( !t_held, g_codeEnv.armed, msg );
  codeRunClose( r );
  memFree( r );
  drvModelFree( m );
}

static void test_held_sends_refused_reads_live_table( void ) {

  enum { R = CZ_ERR_REFUSED };
  // I2C: write, read, select+read, 2 bytes+read, write_read without read, aux select+read, aux write, aux read
  static const int32_t kI2cFree[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
  static const int32_t kI2cHeld[8] = { R, 0, 0, R, R, 0, R, 0 };
  tableRun( "t_opi", VM_FN_POLL, false, kI2cFree, 8, 8 );
  tableRun( "t_opi", VM_FN_POLL, true, kI2cHeld, 8, 4 );
  tableRun( "t_opi", VM_FN_SAFE, true, kI2cFree, 8, 8 );  // drv_safe may send
  // SPI: full duplex, write, read
  static const int32_t kSpiFree[3] = { 0, 0, 0 };
  static const int32_t kSpiHeld[3] = { R, R, 0 };
  tableRun( "t_ops", VM_FN_POLL, false, kSpiFree, 3, 3 );
  tableRun( "t_ops", VM_FN_POLL, true, kSpiHeld, 3, 1 );
  tableRun( "t_ops", VM_FN_SAFE, true, kSpiFree, 3, 3 );
  // UART: write, read (4 bytes came), available
  static const int32_t kUartFree[3] = { 0, 4, 3 };
  static const int32_t kUartHeld[3] = { R, 4, 3 };
  tableRun( "t_opu", VM_FN_POLL, false, kUartFree, 3, 2 );
  tableRun( "t_opu", VM_FN_POLL, true, kUartHeld, 3, 1 );
  tableRun( "t_opu", VM_FN_SAFE, true, kUartFree, 3, 2 );
}

// ---------------------------------------------------------------- retire

// Queued: retired while its poll waits in the queue. The host's bytes go out at once; the STOP job runs after the
// poll, calls no drv_stop (the instance may not send any more) and hands the pool entry back. Inline (idle): drv_stop,
// then the safe bytes, as in M22.
static void retire_while_busy( void ) {

  startFlap();
  int slots = drvCodeSlotsUsed();
  fakeI2cLogClear();
  if ( s_queued ) {

    untilBusy( "f", IO_BUSY_POLL );
    TEST_ASSERT_EQUAL_size_t( 1, drvWorkPending() );
  }
  load( EMPTY );
  ioschedStep();  // retires the node
  if ( s_queued ) {

    TEST_ASSERT_EQUAL_STRING( "w FD 10", logText() );
    TEST_ASSERT_EQUAL_size_t( 2, drvWorkPending() );  // the poll, then STOP
    TEST_ASSERT_EQUAL_INT( slots, drvCodeSlotsUsed() );  // the entry outlives the graph
    TEST_ASSERT_TRUE( drvCodeActuatorStopping() );         // sleep and resets wait for its STOP job
    drvWorkStep();
    TEST_ASSERT_EQUAL_STRING( "w FD 10", logText() );
    TEST_ASSERT_EQUAL_INT( 0, g_codeEnv.calls[VM_FN_STOP] );
  }
  else {

    TEST_ASSERT_EQUAL_STRING( "w 00 10; w FD 10", logText() );
    TEST_ASSERT_EQUAL_INT( 1, g_codeEnv.calls[VM_FN_STOP] );
  }
  TEST_ASSERT_EQUAL_INT( slots - 1, drvCodeSlotsUsed() );
  TEST_ASSERT_FALSE( drvCodeActuatorStopping() );
  start( FLAP );  // a new node gets an entry and starts again
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "f" )->status );
}
BOTH( retire_while_busy )

// ---------------------------------------------------------------- traps and budgets

static void budget_time_error_then_retry_5s( void ) {

  startFlap();
  fakeI2cLogClear();
  graphEnvSet( "f.mode", "2" );
  runMs( 60 );  // the input change writes first, then the poll waits 160 ms
  settle();
  node_ctx_t * n = node( "f" );
  TEST_ASSERT_EQUAL_UINT8( NODE_ERROR, n->status );
  TEST_ASSERT_EQUAL_STRING( "budget", n->ioErr.code );
  TEST_ASSERT_EQUAL_STRING( "poll", n->ioErr.seq );
  TEST_ASSERT_NOT_NULL_MESSAGE( strstr( n->ioErr.msg, "import time over 150 ms" ), n->ioErr.msg );
  TEST_ASSERT_EQUAL_STRING( "w 06 05; w FD 10", logText() );  // the host's bytes at once; dead: no drv_safe
  TEST_ASSERT_EQUAL_INT( 0, g_codeEnv.calls[VM_FN_SAFE] );
  TEST_ASSERT_EQUAL_UINT8( 1, n->ioTraps );
  graphEnvTicks( 1 );
  GRAPH_EXPECT( "f.at", "null" );
  runMs( 4500 );
  TEST_ASSERT_EQUAL_INT( 1, g_codeEnv.calls[VM_FN_INIT] );  // no retry before 5 s
  runMs( 700 );
  settle();
  TEST_ASSERT_EQUAL_INT( 2, g_codeEnv.calls[VM_FN_INIT] );  // a new instance
  TEST_ASSERT_EQUAL_UINT8( 2, node( "f" )->ioTraps );       // and the same budget again
  graphEnvSet( "f.mode", "0" );
  runMs( 5200 );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "f" )->status );
  TEST_ASSERT_EQUAL_UINT8( 0, node( "f" )->ioTraps );
}
BOTH( budget_time_error_then_retry_5s )

static void stopped_after_three( void ) {

  start( TRAP );
  graphEnvSet( "p.mode", "1" );
  runMs( 100 );
  TEST_ASSERT_EQUAL_STRING( "trap", node( "p" )->ioErr.code );
  TEST_ASSERT_EQUAL_UINT8( 1, node( "p" )->ioTraps );
  runMs( 5100 );
  TEST_ASSERT_EQUAL_UINT8( 2, node( "p" )->ioTraps );
  runMs( 5100 );
  node_ctx_t * n = node( "p" );
  TEST_ASSERT_TRUE( n->ioOff );
  TEST_ASSERT_EQUAL_UINT8( NODE_ERROR, n->status );
  TEST_ASSERT_EQUAL_STRING( "stopped", n->ioErr.code );
  TEST_ASSERT_EQUAL_STRING_LEN( "drv_poll: ", n->ioErr.msg, 10 );
  TEST_ASSERT_NOT_NULL_MESSAGE( strstr( n->ioErr.msg, ", 3 times in a row" ), n->ioErr.msg );
  TEST_ASSERT_EQUAL_INT( 3, g_codeEnv.trapInits );
  runMs( 12000 );
  TEST_ASSERT_EQUAL_INT( 3, g_codeEnv.trapInits );  // nothing more runs
  graphEnvSet( "p.mode", "0" );
  load( TRAP );  // a graph swap clears it, carried nodes included
  runMs( 100 );
  TEST_ASSERT_FALSE( node( "p" )->ioOff );
  TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "p" )->status );
  TEST_ASSERT_EQUAL_UINT8( 0, node( "p" )->ioTraps );
  TEST_ASSERT_EQUAL_INT( 4, g_codeEnv.trapInits );
}
BOTH( stopped_after_three )

static void traps_reset_by_poll( void ) {

  start( TRAP );
  for ( int k = 0; k < 4; ++k ) {

    graphEnvSet( "p.mode", "1" );
    runMs( 100 );
    TEST_ASSERT_EQUAL_STRING( "trap", node( "p" )->ioErr.code );
    TEST_ASSERT_EQUAL_UINT8( 1, node( "p" )->ioTraps );  // never more: a poll succeeded in between
    graphEnvSet( "p.mode", "0" );
    runMs( 5200 );
    TEST_ASSERT_EQUAL_UINT8( NODE_OK, node( "p" )->status );
    TEST_ASSERT_EQUAL_UINT8( 0, node( "p" )->ioTraps );
  }
  TEST_ASSERT_FALSE( node( "p" )->ioOff );
  TEST_ASSERT_EQUAL_INT( 5, g_codeEnv.trapInits );
}
BOTH( traps_reset_by_poll )

// ---------------------------------------------------------------- timing, stores

// §2.10: outputs computed from the inputs of tick k reach the graph at tick k + 1 or later.
static void logic_one_tick_late( void ) {

  start( SUM );
  GRAPH_EXPECT( "s.sum", "0" );
  graphEnvSet( "s.a", "1" );
  graphEnvSet( "s.b", "2" );
  graphEnvTicks( 1 );  // tick k takes the inputs
  GRAPH_EXPECT( "s.sum", "0" );
  for ( int k = 0; k < 4; ++k ) {  // the io side polls (and in queued mode picks the result up)

    halHostAdvanceUs( 10000 );
    ioRound();
  }
  GRAPH_EXPECT( "s.sum", "0" );  // computed, not shown before a tick
  graphEnvTicks( 1 );
  GRAPH_EXPECT( "s.sum", "3" );
  s_nextTickUs = halNowUs();
  runMs( 100 );
  GRAPH_EXPECT( "s.sum", "3" );
  TEST_ASSERT_TRUE( graphEnvValue( "s.polls" ).num >= 5 );
}
BOTH( logic_one_tick_late )

static int32_t storedLast( void ) {

  kv_store_t * s    = kvstoreOpen( "t_store" );
  int32_t      last = -1;
  TEST_ASSERT_EQUAL_INT32( sizeof last, kvstoreGet( s, "last", (uint8_t *)&last, sizeof last ) );
  kvstoreClose( s );
  return last;
}

static void store_persists_across_reload( void ) {

  start( STORE );
  GRAPH_EXPECT( "c.last", "null" );
  runMs( 200 );
  TEST_ASSERT_TRUE( graphEnvValue( "c.count" ).num >= 9 );
  start( EMPTY );  // drv_stop stores the count
  int32_t last = storedLast();
  TEST_ASSERT_TRUE( last >= 9 );
  start( STORE );
  char want[16];
  snprintf( want, sizeof want, "%d", (int)last );
  GRAPH_EXPECT( "c.last", want );
  // across a reboot: written to /kv/t_store.json, RAM forgotten
  start( EMPTY );
  last = storedLast();
  kvstoreFlush();
  drvCodeReset();
  kvstoreInit();
  start( STORE );
  snprintf( want, sizeof want, "%d", (int)last );
  GRAPH_EXPECT( "c.last", want );
}
BOTH( store_persists_across_reload )

// ---------------------------------------------------------------- validation (§2.8 rule limits)

static bool hasLimit( const problems_t * t_p, const char * t_part ) {

  for ( int k = 0; k < t_p->count; ++k ) {

    if ( 0 == strcmp( t_p->items[k].rule, "limits" ) && strstr( t_p->items[k].msg, t_part ) ) {

      return true;
    }
  }
  return false;
}

static int limitCount( const problems_t * t_p ) {

  int n = 0;
  for ( int k = 0; k < t_p->count; ++k ) {

    n += 0 == strcmp( t_p->items[k].rule, "limits" );
  }
  return n;
}

// A configuration with code nodes "<type>" listed in t_types (space-separated) and t_extra appended to the nodes.
static const problems_t * validate( const char * t_types, const char * t_extra ) {

  static char json[2048];
  char        types[256];
  snprintf( types, sizeof types, "%s", t_types );
  snprintf( json, sizeof json, HEAD "'nodes':[" );
  int k = 0;
  for ( char * t = strtok( types, " " ); t; t = strtok( NULL, " " ) ) {

    size_t n = strlen( json );
    snprintf( json + n, sizeof json - n, "%s{'id':'n%d','type':'drv:%s'}", k ? "," : "", k, t );
    k++;
  }
  size_t n = strlen( json );
  snprintf( json + n, sizeof json - n, "%s],'links':[]}", t_extra ? t_extra : "" );
  return graphEnvValidate( json );
}

static void registerWasm( const char * t_id ) {

  char         text[2048];
  const char * base = codeEnvManifest( "t_l1" );
  const char * at   = strstr( base, "\"t_l1\"" );
  snprintf( text, sizeof text, "%.*s\"%s\"%s", (int)( at - base ), base, t_id, at + 6 );
  codeEnvRegisterAs( text, DRV_CODE_WASM, 4096 );
}

static void test_validation_limits_6_4_native_once( void ) {

  registerWasm( "w_a" );
  registerWasm( "w_b" );
  registerWasm( "w_c" );
  registerWasm( "w_d" );
  registerWasm( "w_e" );
  for ( int k = 1; k <= 7; ++k ) {

    char id[8];
    snprintf( id, sizeof id, "t_l%d", k );
    codeEnvRegister( id );
  }
  const problems_t * p = validate( "w_a w_a w_b w_b w_c w_d", NULL );  // 6 blocks of 4 packages
  TEST_ASSERT_EQUAL_INT_MESSAGE( 0, limitCount( p ), p->count ? p->items[0].msg : "" );
  p = validate( "w_a w_a w_b w_b w_c w_d w_d", NULL );
  TEST_ASSERT_TRUE( hasLimit( p, "More than 6 code blocks (7)" ) );
  TEST_ASSERT_EQUAL_INT( 1, limitCount( p ) );
  p = validate( "w_a w_b w_c w_d w_e", NULL );
  TEST_ASSERT_TRUE( hasLimit( p, "More than 4 code packages (5)" ) );
  TEST_ASSERT_EQUAL_INT( 1, limitCount( p ) );
  p = validate( "t_l1 t_l2 t_l3 t_l4 t_l5 t_l6 t_l7", NULL );  // native packages count the same
  TEST_ASSERT_TRUE( hasLimit( p, "More than 6 code blocks (7)" ) );
  TEST_ASSERT_TRUE( hasLimit( p, "More than 4 code packages (7)" ) );
  p = validate( "t_sum t_sum", NULL );
  TEST_ASSERT_TRUE( hasLimit( p, "drv:t_sum runs natively and can be used once" ) );
  p = validate( "t_sum t_sum t_sum", NULL );
  TEST_ASSERT_EQUAL_INT( 1, limitCount( p ) );  // told once
  p = validate( "w_a w_a", NULL );                // wasm packages may run several times
  TEST_ASSERT_EQUAL_INT( 0, limitCount( p ) );
  // code blocks count against the 8 devices too
  problem_t  items[4];
  problems_t probs;
  problemsInit( &probs, items, 4 );
  static const char kSensor[] =
    "{\"driver\":1,\"id\":\"dsen\",\"version\":\"1.0.0\",\"name\":\"Sen\",\"summary\":\"Test sensor\",\"category\":\"sensor\",\"init\":[],"
    "\"i2c\":{\"addr\":[\"0x10\",\"0x11\",\"0x12\"]},\"outputs\":[{\"id\":\"at\",\"name\":\"At\",\"type\":\"num\"}],"
    "\"poll\":{\"every_ms\":20,\"ops\":[{\"w\":\"07\",\"r\":1,\"to\":\"p\"},{\"set\":{\"at\":\"u8(p,0)\"}}]},"
    "\"tests\":[{\"name\":\"t\",\"poll\":[\"w 07\",\"r 2A\"],\"expect\":{\"at\":42}}]}";
  drv_install_t res;
  TEST_ASSERT_EQUAL_MESSAGE( ERR_OK, drvRegistryInstall( kSensor, strlen( kSensor ), true, &res, &probs ),
                             probs.count ? items[0].msg : "" );
  const char * three = ",{'id':'d0','type':'drv:dsen','params':{'addr':'0x10'}},"
                       "{'id':'d1','type':'drv:dsen','params':{'addr':'0x11'}},"
                       "{'id':'d2','type':'drv:dsen','params':{'addr':'0x12'}}";
  p = validate( "w_a w_a w_b w_b w_c", three );
  TEST_ASSERT_EQUAL_INT_MESSAGE( 0, limitCount( p ), p->count ? p->items[0].msg : "" );
  p = validate( "w_a w_a w_b w_b w_c w_d", three );
  TEST_ASSERT_TRUE( hasLimit( p, "More than 8 devices on Qwiic and J40 (9)" ) );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_pending_start_then_run_inline );
  RUN_TEST( test_pending_start_then_run_queued );
  RUN_TEST( test_hold_during_pending_init_sends_safe_first_inline );
  RUN_TEST( test_hold_during_pending_init_sends_safe_first_queued );
  RUN_TEST( test_held_sends_refused_reads_live_inline );
  RUN_TEST( test_held_sends_refused_reads_live_queued );
  RUN_TEST( test_held_sends_refused_reads_live_table );
  RUN_TEST( test_drv_safe_may_send_inline );
  RUN_TEST( test_drv_safe_may_send_queued );
  RUN_TEST( test_retire_while_busy_inline );
  RUN_TEST( test_retire_while_busy_queued );
  RUN_TEST( test_budget_time_error_then_retry_5s_inline );
  RUN_TEST( test_budget_time_error_then_retry_5s_queued );
  RUN_TEST( test_stopped_after_three_inline );
  RUN_TEST( test_stopped_after_three_queued );
  RUN_TEST( test_traps_reset_by_poll_inline );
  RUN_TEST( test_traps_reset_by_poll_queued );
  RUN_TEST( test_logic_one_tick_late_inline );
  RUN_TEST( test_logic_one_tick_late_queued );
  RUN_TEST( test_store_persists_across_reload_inline );
  RUN_TEST( test_store_persists_across_reload_queued );
  RUN_TEST( test_validation_limits_6_4_native_once );
  return UNITY_END();
}
