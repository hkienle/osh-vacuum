// test_runtime.c – The running graph (PLAN §4.3): evaluation order, feedback through `previous`, invalid propagation,
// implicit conversions, hot swap with state carry-over, overrides, live parameters, limits, the io epoch and the
// rule that a tick never allocates. A test-only node type "probe" counts its hook calls.
#include <string.h>

#include "base/events.h"
#include "base/json.h"
#include "base/mem.h"
#include "graph/catalog.h"
#include "graph/runtime.h"
#include "graph_env.h"
#include "unity.h"

// ---------------------------------------------------------------- probe node type

enum { PROBE_IN, PROBE_LABEL };
enum { PROBE_OUT, PROBE_COUNT, PROBE_ECHO };

typedef struct {
  float count;
} probe_state_t;

static int  s_inits, s_deinits, s_params;
static char s_lastParam[20];

static const char kProbeDescriptor[] = CZ_JSON( {
  "name": "Probe",
  "category": "logic",
  "summary": "Test node",
  "inputs": [ { "id": "in", "name": "In", "type": "num" }, { "id": "label", "name": "Label", "type": "text" } ],
  "outputs": [
    { "id": "out", "name": "Out", "type": "num" },
    { "id": "count", "name": "Count", "type": "num" },
    { "id": "echo", "name": "Echo", "type": "text" }
  ],
  "params": [
    { "id": "slot", "name": "Slot", "type": "num", "default": 0, "rebuild": true },
    { "id": "level", "name": "Level", "type": "num", "default": 1, "min": 0, "max": 10 }
  ],
  "resources": [ "probe:{slot}" ]
} );

static err_t probeInit( node_ctx_t * t_n ) {

  s_inits++;
  return 99 == paramNum( t_n, "slot" ) ? ERR_UNSUPPORTED : ERR_OK;
}

static void probeTick( node_ctx_t * t_n ) {

  probe_state_t * st = t_n->state;
  st->count++;
  outNum( t_n, PROBE_OUT, inNum( t_n, PROBE_IN ) * paramNum( t_n, "level" ) );
  outNum( t_n, PROBE_COUNT, st->count );
  outText( t_n, PROBE_ECHO, inText( t_n, PROBE_LABEL ) );
}

static err_t probeParam( node_ctx_t * t_n, const char * t_id ) {

  (void)t_n;
  s_params++;
  strCopy( s_lastParam, sizeof s_lastParam, t_id );
  return ERR_OK;
}

static void probeDeinit( node_ctx_t * t_n ) {

  (void)t_n;
  s_deinits++;
}

static const node_type_t kProbe = {
  .type       = "probe",
  .rev        = 1,
  .descriptor = kProbeDescriptor,
  .stateSize  = sizeof( probe_state_t ),
  .init       = probeInit,
  .tick       = probeTick,
  .param      = probeParam,
  .deinit     = probeDeinit,
};

void setUp( void ) {

  graphEnvSetUp();
  TEST_ASSERT_EQUAL_STRING( "ok", errName( catalogAddNative( &kProbe, NULL ) ) );
  s_inits = s_deinits = s_params = 0;
  s_lastParam[0]                 = 0;
}

void tearDown( void ) { graphEnvTearDown(); }

// ---------------------------------------------------------------- helpers

#define HEAD "{'caznic':1,'id':'t','name':'T',"

static node_ctx_t * node( const char * t_id ) {

  const graph_t * g = runtimeGraph();
  int             k = graphFindNode( g, t_id );
  TEST_ASSERT_TRUE_MESSAGE( k >= 0, t_id );
  return &g->nodes[k];
}

static void param( const char * t_node, const char * t_param, const char * t_json, err_t t_expect ) {

  char *   text  = graphEnvJson( t_json );
  cJSON *  value = jsonParse( text, strlen( text ) );
  uint32_t gen   = 0;
  problem_t  items[4];
  problems_t problems;
  problemsInit( &problems, items, 4 );
  TEST_ASSERT_EQUAL_STRING( errName( t_expect ), errName( runtimeParam( t_node, t_param, value, &problems, &gen ) ) );
  cJSON_Delete( value );
  memFree( text );
}

static err_t force( const char * t_port, const char * t_json, uint32_t t_ttl ) {

  char *  text  = graphEnvJson( t_json );
  cJSON * value = jsonParse( text, strlen( text ) );
  err_t   err   = runtimeOverrideSet( t_port, value, t_ttl );
  cJSON_Delete( value );
  memFree( text );
  return err;
}

// ---------------------------------------------------------------- order, propagation, cycles

static void test_order_tie_break( void ) {

  graphEnvLoad( HEAD "'nodes':[{'id':'z','type':'const_num'},{'id':'y','type':'math'},{'id':'x','type':'math'},"
                     "{'id':'a','type':'const_num'}],'links':[['z.out','y.a'],['y.out','x.a']]}" );
  const graph_t * g        = runtimeGraph();
  const char *    expect[] = { "a", "z", "y", "x" };
  for ( int k = 0; k < 4; ++k ) {

    TEST_ASSERT_EQUAL_STRING( expect[k], g->nodes[g->order[k]].id );
  }
}

static void test_signal_crosses_graph_in_one_tick( void ) {

  graphEnvLoad( HEAD "'nodes':[{'id':'m2','type':'math','params':{'op':'multiply','b':2}},"
                     "{'id':'m1','type':'math','params':{'b':1}},{'id':'c','type':'const_num','params':{'value':5}}],"
                     "'links':[['c.out','m1.a'],['m1.out','m2.a']]}" );
  GRAPH_EXPECT( "m2.out", "12" );
}

static void test_feedback_through_previous( void ) {

  graphEnvLoad( HEAD "'nodes':[{'id':'p','type':'previous'},{'id':'add','type':'math','params':{'b':1}}],"
                     "'links':[['p.out','add.a'],['add.out','p.in']]}" );
  GRAPH_EXPECT( "add.out", "1" );
  graphEnvTicks( 9 );
  GRAPH_EXPECT( "add.out", "10" );
  TEST_ASSERT_EQUAL_STRING( "invalid_graph",
                            errName( graphEnvTryLoad( HEAD "'nodes':[{'id':'a','type':'math'},{'id':'b','type':'math'}],"
                                                           "'links':[['a.out','b.a'],['b.out','a.a']]}" ) ) );
  TEST_ASSERT_TRUE( problemsHasRule( graphEnvProblems(), "cycle" ) );
  TEST_ASSERT_EQUAL_STRING( "a", graphEnvProblems()->items[0].node );
}

static void test_invalid_propagation_and_conversions( void ) {

  graphEnvLoad( HEAD "'nodes':[{'id':'m','type':'math'},{'id':'c','type':'compare'},{'id':'f','type':'fallback'},"
                     "{'id':'b','type':'const_bool','params':{'value':true}},{'id':'n','type':'not'},"
                     "{'id':'h','type':'const_num','params':{'value':0.7}},{'id':'pu','type':'pulse'},"
                     "{'id':'p1','type':'probe'},{'id':'p2','type':'probe','params':{'slot':1}},{'id':'m2','type':'math'}],"
                     "'links':[['m.out','c.a'],['m.out','f.in'],['b.out','m2.a'],['h.out','n.in'],"
                     "['pu.remaining','p1.label'],['b.out','p2.label']]}" );
  TEST_ASSERT_EQUAL_STRING( "ok", errName( force( "m.a", "null", 1000 ) ) );
  graphEnvTicks( 1 );
  GRAPH_EXPECT( "c.out", "null" );
  GRAPH_EXPECT( "f.out", "0" );
  GRAPH_EXPECT( "f.valid", "false" );
  GRAPH_EXPECT( "m2.out", "1" );            // bool → num
  GRAPH_EXPECT( "n.out", "false" );         // num 0.7 → bool true
  GRAPH_EXPECT( "p1.echo", "'0.0 s'" );     // num → text with the source's decimals and unit
  GRAPH_EXPECT( "p2.echo", "'ON'" );        // bool → text
  GRAPH_EXPECT( "p1.label", "'0.0 s'" );
}

// ---------------------------------------------------------------- hot swap

static void test_hot_swap_carries_state( void ) {

  graphEnvLoad( HEAD "'nodes':[{'id':'t','type':'toggle'},{'id':'p','type':'probe','params':{'level':2}}],'links':[]}" );
  TEST_ASSERT_EQUAL_STRING( "ok", errName( force( "t.trigger", "true", 100 ) ) );
  graphEnvTicks( 4 );
  GRAPH_EXPECT( "t.state", "true" );
  GRAPH_EXPECT( "p.count", "5" );
  TEST_ASSERT_EQUAL_INT( 1, s_inits );
  // Same ids and types, a changed live parameter and an extra node: state moves over, only `param` is called.
  graphEnvLoad( HEAD "'nodes':[{'id':'t','type':'toggle'},{'id':'p','type':'probe','params':{'level':3}},"
                     "{'id':'c','type':'const_num'}],'links':[]}" );
  GRAPH_EXPECT( "t.state", "true" );
  GRAPH_EXPECT( "p.count", "6" );
  TEST_ASSERT_EQUAL_INT( 1, s_inits );
  TEST_ASSERT_EQUAL_INT( 0, s_deinits );
  TEST_ASSERT_EQUAL_INT( 1, s_params );
  TEST_ASSERT_EQUAL_STRING( "level", s_lastParam );
  // A structural parameter changed: the probe starts over; the toggle with a different type is fresh as well.
  graphEnvLoad( HEAD "'nodes':[{'id':'t','type':'edge'},{'id':'p','type':'probe','params':{'slot':1}}],'links':[]}" );
  GRAPH_EXPECT( "p.count", "1" );
  TEST_ASSERT_EQUAL_INT( 2, s_inits );
  TEST_ASSERT_EQUAL_INT( 1, s_deinits );
  GRAPH_EXPECT( "t.rise", "false" );
}

static void test_pending_graph_is_replaced( void ) {

  graphEnvLoad( HEAD "'nodes':[{'id':'p','type':'probe'}],'links':[]}" );
  uint32_t g1 = runtimeGeneration();
  TEST_ASSERT_EQUAL_STRING( "ok", errName( graphEnvTryLoad( HEAD "'nodes':[{'id':'a','type':'probe'}],'links':[]}" ) ) );
  TEST_ASSERT_EQUAL_STRING( "ok", errName( graphEnvTryLoad( HEAD "'nodes':[{'id':'b','type':'probe'}],'links':[]}" ) ) );
  TEST_ASSERT_TRUE( runtimeSwapPending() );
  TEST_ASSERT_EQUAL_UINT32( g1, runtimeGeneration() );
  graphEnvTicks( 1 );
  TEST_ASSERT_EQUAL_UINT32( g1 + 2, runtimeGeneration() );
  TEST_ASSERT_TRUE( graphFindNode( runtimeGraph(), "b" ) >= 0 );
  TEST_ASSERT_EQUAL_INT( 2, s_inits );  // the replaced pending graph never started
}

static void test_io_epoch_defers_free( void ) {

  graphEnvLoad( HEAD "'nodes':[{'id':'a','type':'probe'}],'links':[]}" );
  TEST_ASSERT_NOT_NULL( runtimeIoEnter() );
  graphEnvLoad( HEAD "'nodes':[{'id':'b','type':'probe'}],'links':[]}" );  // swaps; graph a stays retired
  uint32_t gb = runtimeGeneration();
  TEST_ASSERT_EQUAL_STRING( "ok", errName( graphEnvTryLoad( HEAD "'nodes':[{'id':'c','type':'probe'}],'links':[]}" ) ) );
  graphEnvTicks( 3 );
  TEST_ASSERT_EQUAL_UINT32( gb, runtimeGeneration() );  // waits until the retired graph is freed
  runtimeIoLeave();
  graphEnvTicks( 2 );
  TEST_ASSERT_TRUE( graphFindNode( runtimeGraph(), "c" ) >= 0 );
}

static void test_failed_init( void ) {

  eventsInit();
  graphEnvLoad( HEAD "'nodes':[{'id':'p','type':'probe','params':{'slot':99}},{'id':'c','type':'const_num',"
                     "'params':{'value':3}}],'links':[]}" );
  node_ctx_t * p = node( "p" );
  TEST_ASSERT_TRUE( p->failed );
  TEST_ASSERT_EQUAL_INT( NODE_ERROR, p->status );
  TEST_ASSERT_EQUAL_STRING( "unsupported", p->err.code );
  GRAPH_EXPECT( "p.count", "null" );
  GRAPH_EXPECT( "c.out", "3" );
  event_t e;
  TEST_ASSERT_TRUE( eventsTake( &e ) );
  TEST_ASSERT_EQUAL_INT( EVT_NODE, e.kind );
  TEST_ASSERT_EQUAL_STRING( "error", e.b );
}

// ---------------------------------------------------------------- overrides

static void test_overrides( void ) {

  graphEnvLoad( HEAD "'nodes':[{'id':'c','type':'const_num','params':{'value':5}},{'id':'m','type':'math','params':{'b':1}}],"
                     "'links':[['c.out','m.a']]}" );
  GRAPH_EXPECT( "m.out", "6" );
  TEST_ASSERT_EQUAL_STRING( "ok", errName( force( "c.out", "10", 50 ) ) );
  graphEnvTicks( 1 );
  GRAPH_EXPECT( "c.out", "10" );
  GRAPH_EXPECT( "m.out", "11" );  // an overridden output feeds the links
  graphEnvTicks( 4 );
  GRAPH_EXPECT( "m.out", "11" );
  graphEnvTicks( 1 );
  GRAPH_EXPECT( "m.out", "6" );   // expired after 50 ms
  TEST_ASSERT_EQUAL_STRING( "ok", errName( force( "m.a", "20", 1000 ) ) );
  graphEnvTicks( 1 );
  GRAPH_EXPECT( "m.out", "21" );  // an overridden input replaces its link
  TEST_ASSERT_TRUE( runtimeOverrideClear( "m.a" ) );
  TEST_ASSERT_FALSE( runtimeOverrideClear( "m.a" ) );
  graphEnvTicks( 1 );
  GRAPH_EXPECT( "m.out", "6" );
  TEST_ASSERT_EQUAL_STRING( "not_found", errName( force( "m.zz", "1", 100 ) ) );
  TEST_ASSERT_EQUAL_STRING( "not_found", errName( force( "zz.a", "1", 100 ) ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", errName( force( "m.a", "'#FF0000'", 100 ) ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", errName( force( "m.a", "1", 0 ) ) );
  TEST_ASSERT_EQUAL_STRING( "bad_args", errName( force( "m.a", "1", 5001 ) ) );
}

static void test_overrides_across_swaps_and_table_full( void ) {

  graphEnvLoad( HEAD "'nodes':[{'id':'m','type':'math','params':{'b':1}}],'links':[]}" );
  TEST_ASSERT_EQUAL_STRING( "ok", errName( force( "m.a", "4", 5000 ) ) );
  graphEnvLoad( HEAD "'nodes':[{'id':'m','type':'math','params':{'b':2}},{'id':'k','type':'const_num'}],'links':[]}" );
  GRAPH_EXPECT( "m.out", "6" );  // still forced after the swap
  graphEnvLoad( HEAD "'nodes':[{'id':'k','type':'const_num'}],'links':[]}" );
  graphEnvLoad( HEAD "'nodes':[{'id':'m','type':'math','params':{'b':2}}],'links':[]}" );
  GRAPH_EXPECT( "m.out", "2" );  // dropped while the node was gone
  graphEnvLoad( HEAD "'nodes':[{'id':'l1','type':'logic'},{'id':'l2','type':'logic'},{'id':'l3','type':'logic'},"
                     "{'id':'l4','type':'logic'},{'id':'l5','type':'logic'}],'links':[]}" );
  const char * ports[] = { "a", "b", "c", "d" };
  for ( int k = 0; k < 16; ++k ) {

    char port[16];
    snprintf( port, sizeof port, "l%d.%s", 1 + k / 4, ports[k % 4] );
    TEST_ASSERT_EQUAL_STRING( "ok", errName( force( port, "true", 1000 ) ) );
  }
  TEST_ASSERT_EQUAL_STRING( "ok", errName( force( "l1.a", "false", 1000 ) ) );  // refresh of an existing entry
  TEST_ASSERT_EQUAL_STRING( "busy", errName( force( "l5.a", "true", 1000 ) ) );
  TEST_ASSERT_TRUE( runtimeOverrideClear( NULL ) );
  TEST_ASSERT_EQUAL_STRING( "ok", errName( force( "l5.a", "true", 1000 ) ) );
}

// ---------------------------------------------------------------- live parameters

static void test_param_live( void ) {

  graphEnvLoad( HEAD "'nodes':[{'id':'p','type':'probe','ui':{'x':1,'y':2}}],'links':[]}" );
  uint32_t gen = runtimeGeneration();
  TEST_ASSERT_EQUAL_STRING( "ok", errName( force( "p.in", "2", 1000 ) ) );
  param( "p", "level", "3", ERR_OK );
  graphEnvTicks( 1 );
  GRAPH_EXPECT( "p.out", "6" );
  TEST_ASSERT_EQUAL_UINT32( gen, runtimeGeneration() );
  TEST_ASSERT_EQUAL_INT( 1, s_params );
  char * text = configPrint( runtimeGraph()->cfg );
  TEST_ASSERT_NOT_NULL( strstr( text, "\"params\":{\"level\":3}" ) );
  TEST_ASSERT_NOT_NULL( strstr( text, "\"ui\":{\"x\":1,\"y\":2}" ) );  // the rest of the document is kept
  memFree( text );
  param( "p", "level", "3", ERR_OK );  // unchanged: no hook call
  TEST_ASSERT_EQUAL_INT( 1, s_params );
  param( "p", "level", "11", ERR_INVALID_GRAPH );
  param( "p", "nope", "1", ERR_NOT_FOUND );
  param( "q", "level", "1", ERR_NOT_FOUND );
  param( "p", "slot", "4", ERR_OK );  // structural: recompiles
  TEST_ASSERT_TRUE( runtimeSwapPending() );
  graphEnvTicks( 1 );
  TEST_ASSERT_EQUAL_UINT32( gen + 1, runtimeGeneration() );
  TEST_ASSERT_EQUAL_INT( 2, s_inits );
  TEST_ASSERT_EQUAL_STRING( "probe:4", node( "p" )->res[0] );
  GRAPH_EXPECT( "p.out", "6" );  // the live change survived the rebuild
}

static void test_param_live_nodes( void ) {

  graphEnvLoad( HEAD "'nodes':[{'id':'l','type':'levels','params':{'start':2}},"
                     "{'id':'e','type':'expression','params':{'expr':'a + 1'}}],'links':[]}" );
  GRAPH_EXPECT( "l.value", "100" );
  param( "l", "levels", "[10,20]", ERR_OK );  // shorter list: the stage moves into range
  graphEnvTicks( 1 );
  GRAPH_EXPECT( "l.value", "20" );
  GRAPH_EXPECT( "e.out", "1" );
  param( "e", "expr", "'a +'", ERR_INVALID_GRAPH );
  param( "e", "expr", "'a + 5'", ERR_OK );
  graphEnvTicks( 1 );
  GRAPH_EXPECT( "e.out", "5" );
}

// ---------------------------------------------------------------- limits and memory

static void test_limits( void ) {

  char * json = memAlloc( 8192, MEM_BIG );
  size_t n    = (size_t)snprintf( json, 8192, HEAD "'nodes':[" );
  for ( int k = 0; k < kMaxNodes + 1; ++k ) {

    n += (size_t)snprintf( json + n, 8192 - n, "%s{'id':'c%d','type':'const_num'}", k ? "," : "", k );
  }
  snprintf( json + n, 8192 - n, "],'links':[]}" );
  TEST_ASSERT_TRUE( problemsHasRule( graphEnvValidate( json ), "limits" ) );
  TEST_ASSERT_EQUAL_STRING( "invalid_graph", errName( graphEnvTryLoad( json ) ) );
  memFree( json );
}

// Errors found while parsing (format, duplicate ids, limits) refuse the load even though validation proper finds none.
static void test_parse_errors_refuse_the_load( void ) {

  const char * const bad[] = {
    "{'caznic':99,'id':'t','name':'T','nodes':[{'id':'c','type':'const_num'}],'links':[]}",
    HEAD "'nodes':[{'id':'c','type':'const_num'},{'id':'c','type':'const_num'}],'links':[]}",
    HEAD "'nodes':[{'id':'a_node_id_that_is_much_longer_than_allowed','type':'const_num'}],'links':[]}",
  };
  for ( size_t k = 0; k < sizeof bad / sizeof bad[0]; ++k ) {

    uint32_t gen = runtimeGeneration();
    TEST_ASSERT_EQUAL_STRING_MESSAGE( "invalid_graph", errName( graphEnvTryLoad( bad[k] ) ), bad[k] );
    TEST_ASSERT_TRUE( graphEnvProblems()->errors > 0 );
    runtimeTick();
    TEST_ASSERT_EQUAL_UINT32( gen, runtimeGeneration() );  // nothing was queued
  }
  // without a problem list the errors still count
  char *   text = graphEnvJson( bad[1] );
  uint32_t gen  = 0;
  TEST_ASSERT_EQUAL( ERR_INVALID_GRAPH, runtimeLoadText( text, strlen( text ), NULL, &gen ) );
  memFree( text );
}

// A swap copies node state the io task writes (driver buffers, io phase), so it waits while the io task is inside the
// graph; meanwhile the io task does not step in again, so the swap cannot starve.
static void test_swap_waits_for_the_io_task( void ) {

  graphEnvLoad( HEAD "'nodes':[{'id':'c','type':'const_num'}],'links':[]}" );
  const graph_t * old = runtimeGraph();
  TEST_ASSERT_EQUAL_PTR( old, runtimeIoEnter() );  // the io task is inside a node of the old graph
  TEST_ASSERT_EQUAL_STRING( "ok", errName( graphEnvTryLoad( HEAD "'nodes':[{'id':'c','type':'const_num','params':{'value':2}}],'links':[]}" ) ) );
  runtimeTick();
  TEST_ASSERT_EQUAL_PTR( old, runtimeGraph() );
  TEST_ASSERT_TRUE( runtimeSwapPending() );
  runtimeIoLeave();
  TEST_ASSERT_NULL( runtimeIoEnter() );  // a swap is waiting: the io task stays out
  runtimeIoLeave();
  runtimeTick();
  TEST_ASSERT_FALSE( runtimeSwapPending() );
  TEST_ASSERT_TRUE( old != runtimeGraph() );
  TEST_ASSERT_EQUAL_PTR( runtimeGraph(), runtimeIoEnter() );
  runtimeIoLeave();
  graphEnvTicks( 1 );
  GRAPH_EXPECT( "c.out", "2" );
}

static void test_tick_does_not_allocate_and_arena_is_exact( void ) {

  graphEnvLoad( HEAD "'nodes':[{'id':'o','type':'oscillator'},{'id':'f','type':'format','params':{'template':'{} %'}},"
                     "{'id':'g','type':'gradient'},{'id':'s','type':'smooth'},{'id':'p','type':'previous'},"
                     "{'id':'e','type':'expression','params':{'expr':'a * 2'}},{'id':'t','type':'select_text'}],"
                     "'links':[['o.out','f.value'],['o.out','g.t'],['o.out','s.in'],['s.out','p.in'],['p.out','e.a'],"
                     "['o.square','t.cond']]}" );
  const graph_t * g = runtimeGraph();
  TEST_ASSERT_EQUAL_size_t( g->arena.cap, g->arena.used );
  TEST_ASSERT_EQUAL_STRING( "ok", errName( force( "e.b", "1", 5000 ) ) );
  uint32_t before = memAllocCount();
  for ( int k = 0; k < 200; ++k ) {

    runtimeTick();
  }
  TEST_ASSERT_EQUAL_UINT32( before, memAllocCount() );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_order_tie_break );
  RUN_TEST( test_signal_crosses_graph_in_one_tick );
  RUN_TEST( test_feedback_through_previous );
  RUN_TEST( test_invalid_propagation_and_conversions );
  RUN_TEST( test_hot_swap_carries_state );
  RUN_TEST( test_pending_graph_is_replaced );
  RUN_TEST( test_io_epoch_defers_free );
  RUN_TEST( test_failed_init );
  RUN_TEST( test_overrides );
  RUN_TEST( test_overrides_across_swaps_and_table_full );
  RUN_TEST( test_param_live );
  RUN_TEST( test_param_live_nodes );
  RUN_TEST( test_limits );
  RUN_TEST( test_parse_errors_refuse_the_load );
  RUN_TEST( test_tick_does_not_allocate_and_arena_is_exact );
  RUN_TEST( test_swap_waits_for_the_io_task );
  return UNITY_END();
}
