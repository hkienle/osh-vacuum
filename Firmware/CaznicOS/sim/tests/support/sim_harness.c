// sim_harness.c – A booted simulated device for service, on-board node and example tests.
#include "sim_harness.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "base/json.h"
#include "base/mem.h"
#include "fake_i2c.h"
#include "graph/runtime.h"
#include "link_env.h"
#include "test_env.h"

enum { kMaxReplays = 4 };

static int32_t       m_liveAtStart;
static cJSON *       m_files[kMaxReplays];
static fake_replay_t m_replays[kMaxReplays];
static int           m_replayCount;
static uint32_t      m_edges;
static bool          m_lastMotEn;

void harnessSetUp( void ) {

  char root[64];
  m_liveAtStart = memLiveBlocks();
  m_replayCount = 0;
  snprintf( root, sizeof root, "fs-%ld", (long)getpid() );  // ctest may run test programs in parallel
  halHostSetFsRoot( root );
  halFsFormat();
  graphEnvPrepare();
  simDeviceStart();
  halHostSetLogEcho( NULL != getenv( "CAZNIC_LOG" ) );
  m_edges     = 0;
  m_lastMotEn = halHostBoard()->motorEn;
}

void harnessTearDown( void ) {

  linkEnvResetAll();
  simDeviceStop();
  halHostDropFs();
  for ( int k = 0; k < m_replayCount; ++k ) {

    cJSON_Delete( m_files[k] );
  }
  m_replayCount = 0;
  TEST_ASSERT_EQUAL_INT32_MESSAGE( m_liveAtStart, memLiveBlocks(), "memory blocks leaked" );
}

static void sampleMotEn( void ) {

  if ( halHostBoard()->motorEn != m_lastMotEn ) {

    m_lastMotEn = halHostBoard()->motorEn;
    m_edges++;
  }
}

void harnessRun( uint32_t t_ms ) {

  for ( uint32_t t = 0; t < t_ms; t += 5 ) {

    simDeviceRun( 5 );
    sampleMotEn();
  }
}

void harnessLoad( const char * t_json ) {

  err_t err = graphEnvTryLoad( t_json );
  if ( ERR_OK != err ) {

    const problems_t * p = graphEnvProblems();
    char               msg[200];
    snprintf( msg, sizeof msg, "load failed: %s, first problem: %s %s", errName( err ), p->count ? p->items[0].rule : "-",
              p->count ? p->items[0].msg : "-" );
    TEST_FAIL_MESSAGE( msg );
  }
  harnessRun( 10 );
}

void harnessLoadFile( const char * t_relPath ) {

  size_t   len;
  char *   text = testReadFile( t_relPath, &len );
  uint32_t gen;
  problem_t  items[8];
  problems_t problems;
  problemsInit( &problems, items, 8 );
  err_t err = runtimeLoadText( text, len, &problems, &gen );
  memFree( text );
  TEST_ASSERT_EQUAL_STRING_MESSAGE( "ok", errName( err ), problems.count ? items[0].msg : t_relPath );
  TEST_ASSERT_EQUAL_UINT16_MESSAGE( 0, problems.errors, t_relPath );
  harnessRun( 10 );
}

void harnessButton( hal_button_t t_btn, bool t_down ) { halHostBoard()->buttons[t_btn] = t_down; }

void harnessReplay( const char * t_driver, int t_vector, int t_muxCh, uint8_t t_addr ) {

  char path[64];
  snprintf( path, sizeof path, "drivers/%s.json", t_driver );
  TEST_ASSERT_TRUE( m_replayCount < kMaxReplays );
  size_t  len;
  char *  text = testReadFile( path, &len );
  cJSON * doc  = jsonParse( text, len );
  memFree( text );
  TEST_ASSERT_NOT_NULL( doc );
  const cJSON * vector = cJSON_GetArrayItem( cJSON_GetObjectItemCaseSensitive( doc, "tests" ), t_vector );
  TEST_ASSERT_NOT_NULL( vector );
  m_files[m_replayCount] = doc;
  fakeReplayInit( &m_replays[m_replayCount], vector, -1 );
  TEST_ASSERT_TRUE( fakeI2cAdd( t_muxCh, t_addr, fakeReplayXfer, &m_replays[m_replayCount] ) );
  m_replayCount++;
}

uint32_t harnessRunUntil( bool ( *t_cond )( void ), uint32_t t_maxMs ) {

  for ( uint32_t t = 0; t <= t_maxMs; t += 10 ) {

    if ( t_cond() ) {

      return t;
    }
    harnessRun( 10 );
  }
  return UINT32_MAX;
}

uint32_t harnessMotEnEdges( void ) {

  uint32_t n = m_edges;
  m_edges    = 0;
  return n;
}

int harnessNodeState( const char * t_node ) {

  const graph_t * g = runtimeGraph();
  int             k = graphFindNode( g, t_node );
  TEST_ASSERT_TRUE_MESSAGE( k >= 0, t_node );
  return g->nodes[k].status;
}
