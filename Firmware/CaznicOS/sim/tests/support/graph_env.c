// graph_env.c – Fixture for graph tests: native catalog, runtime, single-quote JSON and a table-driven node runner.
#include "graph_env.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "base/json.h"
#include "base/mem.h"
#include "graph/catalog.h"
#include "graph/layers.h"
#include "graph/runtime.h"
#include "graph/validate.h"
#include "nodes/nodes.h"
#include "services/remember.h"
#include "test_env.h"

enum { kProblemCap = 64, kSticky = 8 };

static problem_t  m_items[kProblemCap];
static problems_t m_problems;
static int32_t    m_liveAtStart;
static struct {
  char port[40];
  char json[64];
} m_sticky[kSticky];
static int  m_stickyCount;
static char m_label[80];  // "levels step 3" while graphEnvRun runs, for failure messages

void graphEnvPrepare( void ) {

  m_stickyCount = 0;
  m_label[0]    = 0;
  problemsInit( &m_problems, m_items, kProblemCap );
}

void graphEnvSetUp( void ) {

  testEnvBase();
  m_liveAtStart = memLiveBlocks();
  graphEnvPrepare();
  catalogInit();
  rememberInit();  // kept values survive graphEnvSingle (a restart), not the next test
  int failed = nodesRegister( &m_problems );
  for ( int k = 0; k < m_problems.count; ++k ) {

    printf( "descriptor problem: %s %s\n", m_problems.items[k].path, m_problems.items[k].msg );
  }
  TEST_ASSERT_EQUAL_INT_MESSAGE( 0, failed, m_problems.count ? m_problems.items[0].msg : "?" );
  runtimeInit();
}

void graphEnvTearDown( void ) {

  runtimeShutdown();
  layersShutdown();
  catalogShutdown();
  TEST_ASSERT_EQUAL_INT32_MESSAGE( m_liveAtStart, memLiveBlocks(), "memory blocks leaked" );
}

char * graphEnvJson( const char * t_json ) {

  size_t n   = strlen( t_json );
  char * out = memAlloc( n + 1, MEM_BIG );
  for ( size_t k = 0; k <= n; ++k ) {

    out[k] = '\'' == t_json[k] ? '"' : t_json[k];
  }
  return out;
}

const problems_t * graphEnvValidate( const char * t_json ) {

  char * text = graphEnvJson( t_json );
  problemsClear( &m_problems );
  config_t * cfg = configParse( text, strlen( text ), &m_problems );
  if ( cfg ) {

    validateConfig( cfg, &m_problems );
  }
  configFree( cfg );
  memFree( text );
  return &m_problems;
}

err_t graphEnvTryLoad( const char * t_json ) {

  char *   text = graphEnvJson( t_json );
  uint32_t gen  = 0;
  problemsClear( &m_problems );
  err_t err = runtimeLoadText( text, strlen( text ), &m_problems, &gen );
  memFree( text );
  return err;
}

const problems_t * graphEnvProblems( void ) { return &m_problems; }

uint32_t graphEnvLoad( const char * t_json ) {

  err_t err = graphEnvTryLoad( t_json );
  if ( ERR_OK != err ) {

    char msg[200];
    snprintf( msg, sizeof msg, "load failed: %s, first problem: %s %s", errName( err ),
              m_problems.count ? m_problems.items[0].rule : "-", m_problems.count ? m_problems.items[0].msg : "-" );
    TEST_FAIL_MESSAGE( msg );
  }
  runtimeTick();
  runtimeCollect();
  return runtimeGeneration();
}

void graphEnvSingle( const char * t_type, const char * t_params ) {

  char json[512];
  snprintf( json, sizeof json, "{'caznic':1,'id':'t','name':'T','nodes':[{'id':'n','type':'%s','params':%s}],'links':[]}",
            t_type, t_params ? t_params : "{}" );
  m_stickyCount = 0;
  runtimeShutdown();  // a fresh node: no state carried over, no overrides left from the previous graph
  runtimeInit();
  graphEnvLoad( json );
}

static void applySticky( void ) {

  for ( int k = 0; k < m_stickyCount; ++k ) {

    char *  text  = graphEnvJson( m_sticky[k].json );
    cJSON * value = jsonParse( text, strlen( text ) );
    err_t   err   = runtimeOverrideSet( m_sticky[k].port, value, kOverrideTtlMax );
    cJSON_Delete( value );
    memFree( text );
    TEST_ASSERT_EQUAL_STRING_MESSAGE( "ok", errName( err ), m_sticky[k].port );
  }
}

void graphEnvSet( const char * t_port, const char * t_json ) {

  int k = 0;
  while ( k < m_stickyCount && 0 != strcmp( m_sticky[k].port, t_port ) ) {

    k++;
  }
  TEST_ASSERT_TRUE_MESSAGE( k < kSticky, "too many forced inputs" );
  strCopy( m_sticky[k].port, sizeof m_sticky[k].port, t_port );
  strCopy( m_sticky[k].json, sizeof m_sticky[k].json, t_json );
  m_stickyCount = k == m_stickyCount ? k + 1 : m_stickyCount;
  applySticky();
}

void graphEnvTicks( uint32_t t_ticks ) {

  for ( uint32_t k = 0; k < t_ticks; ++k ) {

    applySticky();
    runtimeTick();
    runtimeCollect();
  }
}

value_t graphEnvValue( const char * t_port ) {

  char             node[24] = { 0 };
  const char *     dot      = strchr( t_port, '.' );
  const graph_t *  g        = runtimeGraph();
  TEST_ASSERT_NOT_NULL_MESSAGE( dot, t_port );
  memcpy( node, t_port, (size_t)( dot - t_port ) < sizeof node - 1 ? (size_t)( dot - t_port ) : sizeof node - 1 );
  int k = graphFindNode( g, node );
  TEST_ASSERT_TRUE_MESSAGE( k >= 0, t_port );
  node_ctx_t * n   = &g->nodes[k];
  int          out = graphOutputIndex( n, dot + 1 );
  if ( out >= 0 ) {

    return n->out[out];
  }
  int in = graphInputIndex( n, dot + 1 );
  TEST_ASSERT_TRUE_MESSAGE( in >= 0, t_port );
  return *nodeIn( n, (uint8_t)in );
}

static void fail( const char * t_port, const char * t_json, const value_t * t_v, int t_line ) {

  char    msg[200];
  cJSON * actual = jsonFromValue( t_v );
  char *  text   = jsonPrint( actual );
  snprintf( msg, sizeof msg, "%s%s%s: expected %s, got %s", m_label, m_label[0] ? ", " : "", t_port, t_json,
            text ? text : "?" );
  memFree( text );
  cJSON_Delete( actual );
  UNITY_TEST_FAIL( t_line, msg );
}

void graphEnvExpect( const char * t_port, const char * t_json, double t_tol, int t_line ) {

  char *  text   = graphEnvJson( t_json );
  cJSON * expect = jsonParse( text, strlen( text ) );
  value_t v      = graphEnvValue( t_port );
  bool    ok     = false;
  memFree( text );
  if ( cJSON_IsNull( expect ) ) {

    ok = !v.valid;
  }
  else if ( cJSON_IsNumber( expect ) ) {

    ok = v.valid && VAL_NUM == v.type && fabs( v.num - expect->valuedouble ) <= t_tol;
  }
  else if ( cJSON_IsBool( expect ) ) {

    ok = v.valid && VAL_BOOL == v.type && v.b == cJSON_IsTrue( expect );
  }
  else if ( cJSON_IsString( expect ) ) {

    cJSON * actual = jsonFromValue( &v );
    ok             = v.valid && cJSON_IsString( actual ) && 0 == strcmp( actual->valuestring, expect->valuestring );
    cJSON_Delete( actual );
  }
  cJSON_Delete( expect );
  if ( !ok ) {

    fail( t_port, t_json, &v, t_line );
  }
}

// Calls t_fn for each "key=value" pair of a space-separated list (values may be quoted with '), with the key
// prefixed "n.".
static void eachPair( const char * t_list, int t_line, void ( *t_fn )( const char * t_port, const char * t_json, int t_line ) ) {

  const char * s = t_list ? t_list : "";
  while ( *s ) {

    char   port[40] = "n.", value[64];
    size_t k = 2, v = 0;
    bool   quoted = false;
    while ( ' ' == *s ) {

      s++;
    }
    while ( *s && '=' != *s && k < sizeof port - 1 ) {

      port[k++] = *s++;
    }
    port[k] = 0;
    TEST_ASSERT_EQUAL_CHAR_MESSAGE( '=', *s, t_list );
    for ( s++; *s && ( quoted || ' ' != *s ) && v < sizeof value - 1; s++ ) {

      quoted ^= '\'' == *s;
      value[v++] = *s;
    }
    value[v] = 0;
    t_fn( port, value, t_line );
  }
}

static void setPair( const char * t_port, const char * t_json, int t_line ) {

  (void)t_line;
  graphEnvSet( t_port, t_json );
}

static void expectPair( const char * t_port, const char * t_json, int t_line ) { graphEnvExpect( t_port, t_json, 1e-3, t_line ); }

void graphEnvRun( const char * t_name, const node_step_t * t_steps, int t_count ) {

  for ( int k = 0; k < t_count; ++k ) {

    snprintf( m_label, sizeof m_label, "%s step %d", t_name, k );
    eachPair( t_steps[k].set, k, setPair );
    graphEnvTicks( t_steps[k].ticks );
    eachPair( t_steps[k].expect, k, expectPair );
  }
  m_label[0] = 0;
}
