// test_drv_load.c – Driver loader (PLAN §5.4 "Load"): every structural and semantic check reports a JSON pointer
// (and a column inside expressions and templates), static analysis (depth, recursion, time budget), the generated
// model and descriptor, versions.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "base/json.h"
#include "base/mem.h"
#include "caznic/limits.h"
#include "driver/drv_exec.h"
#include "driver/drv_load.h"
#include "graph_env.h"
#include "hal_host.h"
#include "test_env.h"
#include "unity.h"

#define H "'driver':1,'id':'tt','version':'1.0.0','name':'T','summary':'S','category':'sensor','i2c':{'addr':['0x44']}"
#define DISPLAY "'display':{'width':128,'height':32,'flush':[{'fb':{'prefix':'40','chunk':32}}]}"

enum { kCap = 32 };

static problem_t  m_items[kCap];
static problems_t m_problems;
static int32_t    m_live;

void setUp( void ) {

  testEnvBase();
  m_live = memLiveBlocks();
  problemsInit( &m_problems, m_items, kCap );
}

void tearDown( void ) { TEST_ASSERT_EQUAL_INT32_MESSAGE( m_live, memLiveBlocks(), "memory blocks leaked" ); }

// Loads single-quoted JSON; returns the model (NULL on failure) and leaves problems in m_problems.
static drv_model_t * load( const char * t_json, bool t_tests, err_t * t_err ) {

  char *        text = graphEnvJson( t_json );
  drv_model_t * m    = NULL;
  problemsClear( &m_problems );
  err_t err = drvLoad( text, strlen( text ), t_tests, &m, &m_problems );
  memFree( text );
  if ( t_err ) {

    *t_err = err;
  }
  return m;
}

typedef struct {
  const char * json;
  const char * path;  // expected JSON pointer, NULL = any
  int          col;   // expected column, -1 = any
  const char * msg;   // substring of the message
} bad_t;

static const bad_t kBad[] = {
  { "{" H ",'init':[", "", -1, "Not valid JSON" },
  { "[1]", "", 0, "JSON object" },
  { "{" H ",'outputs':[{'id':'o','name':'O','type':'num','expert':1}],'init':[]}", "/outputs/0/expert", -1, "true or false" },
  { "{'driver':2,'id':'tt','version':'1.0.0','name':'T','summary':'S','category':'sensor','i2c':{'addr':['0x44']},'init':[]}", "/driver", 0, "must be 1" },
  { "{" H ",'requires':2,'init':[]}", "/requires", 0, "interpreter level" },
  { "{'driver':1,'id':'Tt','version':'1.0.0','name':'T','summary':'S','category':'sensor','i2c':{'addr':['0x44']},'init':[]}", "/id", 0, "[a-z]" },
  { "{'driver':1,'id':'tt','version':'1.0','name':'T','summary':'S','category':'sensor','i2c':{'addr':['0x44']},'init':[]}", "/version", 0, "semantic" },
  { "{'driver':1,'id':'tt','version':'1.0.0','name':'A name that is far too long','summary':'S','category':'sensor','i2c':{'addr':['0x44']},'init':[]}", "/name", 0, "" },
  { "{'driver':1,'id':'tt','version':'1.0.0','name':'T','summary':'S','category':'robot','i2c':{'addr':['0x44']},'init':[]}", "/category", 0, "sensor, input" },
  { "{'driver':1,'id':'tt','version':'1.0.0','name':'T','summary':'S','category':'sensor','init':[]}", "/i2c", 0, "addr" },
  { "{'driver':1,'id':'tt','version':'1.0.0','name':'T','summary':'S','category':'sensor','i2c':{'addr':['0x45']},'init':[]}", "/i2c/addr/0", 0, "current sensor" },
  { "{'driver':1,'id':'tt','version':'1.0.0','name':'T','summary':'S','category':'sensor','i2c':{'addr':['44']},'init':[]}", "/i2c/addr/0", 0, "0x44" },
  { "{'driver':1,'id':'tt','version':'1.0.0','name':'T','summary':'S','category':'sensor','i2c':{'addr':['0x44'],'aux':['0x10','0x11','0x12','0x13','0x14']},'init':[]}", "/i2c/aux/4", 0, "at most" },
  { "{'driver':1,'id':'tt','version':'1.0.0','name':'T','summary':'S','category':'sensor','i2c':{'addr':['0x44'],'speed':5000},'init':[]}", "/i2c/speed", 0, "10000" },
  { "{'driver':1,'id':'tt','version':'1.0.0','name':'T','summary':'S','category':'sensor','i2c':{'addr':['0x44'],'current_ma':300},'init':[]}", "/i2c/current_ma", 0, "250" },
  { "{" H ",'params':[{'id':'p','name':'P','type':'text','default':''}],'init':[]}", "/params/0", 0, "num, bool, enum or color" },
  { "{" H ",'params':[{'id':'addr','name':'P','type':'num','default':0}],'init':[]}", "/params/0", 0, "reserved" },
  { "{" H ",'params':[{'id':'Bad','name':'P','type':'num','default':0}],'init':[]}", "/params/0", 0, "a name must match" },
  { "{" H ",'outputs':[{'id':'o','name':'O','type':'text'}],'init':[]}", "/outputs/0", 0, "num, bool or color" },
  { "{" H ",'inputs':[{'id':'x','name':'X','type':'num'}],'outputs':[{'id':'x','name':'X','type':'num'}],'init':[]}", "/outputs/0", 0, "used twice" },
  { "{" H ",'inputs':[{'id':'c','name':'C','type':'color','default':5}],'init':[]}", "/inputs/0", 0, "default" },
  { "{" H ",'inputs':[{'id':'c','name':'C','type':'bool'}],'safe':{'zz':1},'init':[]}", "/safe/zz", 0, "not an input" },
  { "{" H ",'inputs':[{'id':'c','name':'C','type':'bool'}],'safe':{'c':'x'},'init':[]}", "/safe/c", 0, "port type" },
  { "{" H ",'vars':{'v':'a'},'init':[]}", "/vars/v", 0, "number" },
  { "{" H "," DISPLAY ",'inputs':[{'id':'c','name':'C','type':'bool'}],'init':[]}", "/inputs", 0, "standard display inputs" },
  { "{" H ",'display':{'width':128,'height':12,'flush':[]},'init':[]}", "/display", 0, "multiple of 8" },
  { "{" H ",'display':{'width':128,'height':32,'max_fps':60,'flush':[]},'init':[]}", "/display", 0, "max_fps" },
  { "{" H ",'display':{'width':128,'height':32},'init':[]}", "/display/flush", 0, "flush" },
  { "{" H ",'poll':{'every_ms':5,'ops':[]},'init':[]}", "/poll/every_ms", 0, "between 10" },
  { "{" H ",'write':{'min_ms':-1,'ops':[]},'init':[]}", "/write/min_ms", 0, "min_ms" },
  { "{" H "}", "/init", 0, "required" },
  { "{" H ",'init':{}}", "/init", 0, "required" },
  { "{" H ",'seq':{'Bad':[]},'init':[]}", "/seq/Bad", 0, "named sequences" },
  { "{" H ",'init':[{'w':'01','x':1}]}", "/init/0", 0, "unknown key \"x\"" },
  { "{" H ",'init':[{'w':'01','r to':1}]}", "/init/0", 0, "unknown key \"r to\"" },
  { "{" H ",'init':[{'set':[1]}]}", "/init/0/set", 0, "must be an object" },
  { "{" H ",'init':[{'if':'1','then':[{'set':['x']}]}]}", "/init/0/then/0/set", 0, "must be an object" },
  { "{" H ",'inputs':[{'id':'c','name':'C','type':'bool'}],'safe':[1],'init':[]}", "/safe", 0, "must be an object" },
  { "{" H ",'vars':[1],'init':[]}", "/vars", 0, "must be an object" },
  { "{" H ",'seq':[[]],'init':[]}", "/seq", 0, "must be an object" },
  { "{" H ",'init':[{'foo':1}]}", "/init/0", 0, "first key is the verb" },
  { "{" H ",'init':[5]}", "/init/0", 0, "first key is the verb" },
  { "{" H ",'outputs':[{'id':'o','name':'O','type':'num'}],'poll':{'every_ms':10,'ops':[{'set':{'o':'1 + zz'}}]},'init':[]}", "/poll/ops/0/set/o", 5, "zz" },
  { "{" H ",'outputs':[{'id':'o','name':'O','type':'num'}],'poll':{'every_ms':10,'ops':[{'set':{'o':'(1 + 2'}}]},'init':[]}", "/poll/ops/0/set/o", -1, "" },
  { "{" H ",'outputs':[{'id':'o','name':'O','type':'num'}],'poll':{'every_ms':10,'ops':[{'set':{'o':''}}]},'init':[]}", "/poll/ops/0/set/o", 0, "expression" },
  { "{" H ",'init':[{'set':{}}]}", "/init/0", 0, "at least one" },
  { "{" H ",'init':[{'w':'01 ZZ'}]}", "/init/0/w", 4, "" },
  { "{" H ",'init':[{'w':'01 {1 + qq}'}]}", "/init/0/w", 9, "qq" },
  { "{" H ",'init':[{'w':5}]}", "/init/0/w", 0, "byte template" },
  { "{" H ",'init':[{'w':'{0:u32be} {0:u32be} {0:u32be} {0:u32be} {0:u32be} {0:u32be} {0:u32be} {0:u32be} {0:u32be} {0:u32be} {0:u32be} {0:u32be} {0:u32be} {0:u32be} {0:u32be} {0:u32be} 01'}]}", "/init/0/w", 0, "65" },
  { "{" H ",'init':[{'writes':['01','02 XX']}]}", "/init/0/writes/1", 4, "" },
  { "{" H ",'init':[{'writes':[]}]}", "/init/0", 0, "list of byte templates" },
  { "{" H ",'init':[{'r':2}]}", "/init/0", 0, "a read needs" },
  { "{" H ",'init':[{'r':65,'to':'d'}]}", "/init/0", 0, "a read needs" },
  { "{" H ",'init':[{'w':'01','to':'d'}]}", "/init/0", 0, "\"to\" needs \"r\"" },
  { "{" H ",'init':[{'w':'01','at':'0x0C'}]}", "/init/0", 0, "aux addresses" },
  { "{" H ",'init':[{'wait':0}]}", "/init/0", 0, "\"wait\"" },
  { "{" H ",'init':[{'wait':2500}]}", "/init/0", 0, "\"wait\"" },
  { "{" H ",'init':[{'until':'1','do':[]}]}", "/init/0", 0, "\"timeout\"" },
  { "{" H ",'init':[{'until':'1','do':[],'timeout':3000}]}", "/init/0", 0, "\"timeout\"" },
  { "{" H ",'init':[{'until':'1','do':[],'timeout':10,'every':0}]}", "/init/0", 0, "\"every\"" },
  { "{" H ",'init':[{'until':'1','do':[],'timeout':1,'every':1000}]}", "/init/0", 0, "not be longer than \"timeout\"" },
  { "{" H ",'init':[{'until':'1','timeout':10}]}", "/init/0/do", 0, "op list" },
  { "{" H ",'init':[{'if':'1','then':5}]}", "/init/0/then", 0, "op list" },
  { "{" H ",'init':[{'check':''}]}", "/init/0/check", 0, "expression" },
  { "{" H ",'init':[{'repeat':65,'do':[]}]}", "/init/0", 0, "\"repeat\"" },
  { "{" H ",'init':[{'repeat':1.5,'do':[]}]}", "/init/0", 0, "\"repeat\"" },
  { "{" H ",'outputs':[{'id':'o','name':'O','type':'num'}],'init':[{'repeat':2,'as':'o','do':[]}]}", "/init/0", 0, "local counter" },
  { "{" H ",'init':[{'call':'nope'}]}", "/init/0", 0, "no sequence \"nope\"" },
  { "{" H ",'seq':{'a':[{'call':'b'}],'b':[{'call':'a'}]},'init':[{'call':'a'}]}", NULL, 0, "recursive call" },
  { "{" H ",'seq':{'a':[{'call':'a'}]},'init':[]}", "/seq/a/0", 0, "recursive call of \"a\"" },
  { "{" H ",'init':[{'if':'1','then':[{'if':'1','then':[{'if':'1','then':[{'if':'1','then':[{'if':'1','then':[]}]}]}]}]}]}", "/init/0/then/0/then/0/then/0/then/0/then", 0, "deeper than 4" },
  { "{" H ",'seq':{'a':[{'if':'1','then':[{'if':'1','then':[{'if':'1','then':[]}]}]}]},'init':[{'if':'1','then':[{'call':'a'}]}]}", "/init", 0, "deeper than 4" },
  // a long chain of calls is cut at the limit instead of being followed to its end
  { "{" H ",'seq':{'a':[{'call':'b'}],'b':[{'call':'c'}],'c':[{'call':'d'}],'d':[{'call':'e'}],'e':[{'call':'f'}],"
    "'f':[{'call':'g'}],'g':[{'call':'h'}],'h':[{'w':'00'}]},'init':[{'call':'a'}]}", "/init", 0, "deeper than 4" },
  { "{" H ",'poll':{'every_ms':100,'ops':[{'wait':151}]},'init':[]}", "/poll/ops", 0, "151 ms exceeds the 150 ms budget of poll" },
  { "{" H ",'init':[{'repeat':64,'do':[{'wait':40}]}]}", "/init", 0, "budget of init" },
  { "{" H ",'detect':[{'until':'0','do':[{'w':'01'}],'timeout':100}],'init':[]}", "/detect", 0, "budget of detect" },
  { "{" H ",'params':[{'id':'p','name':'P','type':'num','default':0}],'init':[{'set':{'p':'1'}}]}", "/init/0/set/p", 0, "cannot assign" },
  { "{" H ",'inputs':[{'id':'c','name':'C','type':'num'}],'init':[{'set':{'c':'1'}}]}", "/init/0/set/c", 0, "cannot assign" },
  { "{" H ",'params':[{'id':'p','name':'P','type':'num','default':0}],'init':[{'r':1,'to':'p'}]}", "/init/0", 0, "cannot be a buffer name" },
  { "{" H ",'init':[{'r':1,'to':'d'},{'set':{'d':'1'}}]}", "/init/1/set/d", 0, "cannot assign" },
  { "{" H ",'init':[{'set':{'x':'1'}},{'set':{'y':'u8(x,0)'}}]}", "/init/1/set/y", -1, "" },
  { "{" H ",'init':[{'fb':{'chunk':16}}]}", "/init/0", 0, "display" },
  { "{" H ",'display':{'width':128,'height':32,'flush':[{'fb':{'prefix':'40','chunk':64}}]},'init':[]}", "/display/flush/0", 0, "chunk" },
  { "{" H ",'display':{'width':128,'height':32,'flush':[{'fb':{'prefix':'40','chunk':65537}}]},'init':[]}", "/display/flush/0", 0, "chunk" },
  { "{" H ",'init':[],'tests':{}}", "/tests", 0, "list of test vectors" },
  { "{" H ",'init':[{'r':64,'to':'a'},{'r':64,'to':'b'},{'r':64,'to':'c'},{'r':64,'to':'d'},{'r':1,'to':'e'}]}", "", 0, "buffers need 257 bytes" },
  { "{" H ",'init':[{'r':1,'to':'a'},{'r':1,'to':'b'},{'r':1,'to':'c'},{'r':1,'to':'d'},{'r':1,'to':'e'},{'r':1,'to':'f'},{'r':1,'to':'g'},{'r':1,'to':'h'},{'r':1,'to':'i'}]}", "/init/8", 0, "more than 8 buffers" },
};

static bool hasProblem( const bad_t * t_b ) {

  for ( uint16_t k = 0; k < m_problems.count; ++k ) {

    const problem_t * p = &m_problems.items[k];
    if ( ( !t_b->path || 0 == strcmp( p->path, t_b->path ) ) && ( t_b->col < 0 || p->col == t_b->col ) &&
         strstr( p->msg, t_b->msg ) && 0 == strcmp( p->rule, "driver" ) && SEV_ERROR == p->severity ) {

      return true;
    }
  }
  return false;
}

static void test_every_check_reports_its_path( void ) {

  for ( size_t k = 0; k < sizeof kBad / sizeof kBad[0]; ++k ) {

    err_t         err = ERR_OK;
    drv_model_t * m   = load( kBad[k].json, false, &err );
    char          msg[400];
    snprintf( msg, sizeof msg, "case %u (%s): got %u problems, first \"%s\" at \"%s\":%d", (unsigned)k, kBad[k].msg,
              m_problems.count, m_problems.count ? m_items[0].msg : "", m_problems.count ? m_items[0].path : "",
              m_problems.count ? m_items[0].col : 0 );
    TEST_ASSERT_NULL_MESSAGE( m, msg );
    TEST_ASSERT_NOT_EQUAL_MESSAGE( ERR_OK, err, msg );
    TEST_ASSERT_TRUE_MESSAGE( hasProblem( &kBad[k] ), msg );
  }
}

static void test_too_large_and_null_problems( void ) {

  size_t n    = kMaxDriverBytes + 10;
  char * text = memAlloc( n + 1, MEM_BIG );
  memset( text, ' ', n );
  text[n]          = 0;
  drv_model_t * m  = NULL;
  problemsClear( &m_problems );
  TEST_ASSERT_EQUAL( ERR_TOO_LARGE, drvLoad( text, n, false, &m, &m_problems ) );
  TEST_ASSERT_NULL( m );
  TEST_ASSERT_EQUAL_UINT16( 1, m_problems.errors );
  memFree( text );
  // no problem list: still fails cleanly
  char * bad = graphEnvJson( "{" H ",'init':[{'w':'ZZ'}]}" );
  TEST_ASSERT_EQUAL( ERR_INVALID_DRIVER, drvLoad( bad, strlen( bad ), false, &m, NULL ) );
  TEST_ASSERT_NULL( m );
  memFree( bad );
}

static void test_model_of_a_valid_driver( void ) {

  drv_model_t * m = load( "{" H ",'params':[{'id':'gain','name':'G','type':'num','default':2,'live':true},{'id':'on','name':'On','type':'bool','default':true}],"
            "'inputs':[{'id':'c','name':'C','type':'color','default':'#102030'}],"
            "'outputs':[{'id':'t','name':'T','type':'num'},{'id':'f','name':'F','type':'bool'}],"
            "'vars':{'acc':5},"
            "'seq':{'px':[{'w':'0E {r(c)}'}]},"
            "'init':[{'w':'94'},{'wait':1.5},{'call':'px'}],"
            "'poll':{'every_ms':250,'ops':[{'w':'FD'},{'wait':10},{'r':6,'to':'d'},{'set':{'k':'gain * 2','t':'u8(d,0) * k'}},"
            "{'if':'t > 3','then':[{'set':{'f':'1'}}],'else':[{'set':{'f':'0'}}]}]},"
            "'write':{'min_ms':40,'ops':[{'call':'px'}]},"
            "'deinit':[{'w':'00'}]}",
            false, NULL );
  TEST_ASSERT_NOT_NULL_MESSAGE( m, m_problems.count ? m_items[0].msg : "?" );
  TEST_ASSERT_EQUAL_STRING( "tt", m->id );
  TEST_ASSERT_EQUAL_UINT8( 2, m->paramCount );
  TEST_ASSERT_TRUE( m->paramLive[0] );
  TEST_ASSERT_FALSE( m->paramLive[1] );
  TEST_ASSERT_EQUAL_UINT8( 1, m->inCount );
  TEST_ASSERT_EQUAL_UINT8( 2, m->outCount );
  TEST_ASSERT_EQUAL_UINT8( 1, m->varCount );
  TEST_ASSERT_EQUAL_UINT8( 1, m->localCount );  // k
  TEST_ASSERT_EQUAL_UINT8( 2, m->inBase );
  TEST_ASSERT_EQUAL_UINT8( 3, m->outBase );
  TEST_ASSERT_EQUAL_UINT8( 5, m->varBase );
  TEST_ASSERT_EQUAL_UINT8( 6, m->localBase );
  TEST_ASSERT_EQUAL_UINT8( 7, m->slotCount );
  TEST_ASSERT_EQUAL_DOUBLE( 0x102030, m->inputs[0].def );
  TEST_ASSERT_EQUAL_DOUBLE( 5, m->varInit[0] );
  TEST_ASSERT_EQUAL_UINT8( 1, m->bufCount );
  TEST_ASSERT_EQUAL_UINT16( 6, m->bufBytes );
  TEST_ASSERT_EQUAL_UINT32( 250, m->pollEveryMs );
  TEST_ASSERT_EQUAL_UINT32( 40, m->writeMinMs );
  // per transaction 0.1 ms + 9 clocks per byte (address included) at 400 kHz
  TEST_ASSERT_EQUAL_UINT32( 2, m->worstMs[DRV_SEQ_INIT] );   // 0.145 + 1.5 + 0.168 ms
  TEST_ASSERT_EQUAL_UINT32( 11, m->worstMs[DRV_SEQ_POLL] );  // 0.145 + 10 + 0.258 ms + the call-free rest
  TEST_ASSERT_EQUAL_UINT32( 400000, m->speedHz );
  TEST_ASSERT_EQUAL_UINT32( 50000, m->minBusHz );  // the 10 ms wait dominates: fits at the slowest bus
  TEST_ASSERT_TRUE( m->hasSeq[DRV_SEQ_WRITE] && m->hasSeq[DRV_SEQ_DEINIT] && !m->hasSeq[DRV_SEQ_DETECT] );
  TEST_ASSERT_EQUAL_UINT8( 1, m->namedCount );
  TEST_ASSERT_EQUAL_STRING( "px", drvSeqName( m, DRV_SEQ_NAMED ) );
  TEST_ASSERT_EQUAL_STRING( "poll", drvSeqName( m, DRV_SEQ_POLL ) );
  TEST_ASSERT_NULL( m->tests );
  // op paths at runtime
  char path[48];
  drvOpPath( m, &m->ops[m->seqs[DRV_SEQ_POLL].first + 4], path, sizeof path );
  TEST_ASSERT_EQUAL_STRING( "poll/4", path );
  drvOpPath( m, &m->ops[m->ops[m->seqs[DRV_SEQ_POLL].first + 4].b.first], path, sizeof path );
  TEST_ASSERT_EQUAL_STRING( "poll/4/else/0", path );
  drvOpPath( m, &m->ops[m->seqs[DRV_SEQ_NAMED].first], path, sizeof path );
  TEST_ASSERT_EQUAL_STRING( "seq/px/0", path );
  drvModelFree( m );
}

static const cJSON * findById( const cJSON * t_arr, const char * t_id ) {

  const cJSON * it;
  cJSON_ArrayForEach( it, t_arr ) {

    if ( 0 == strcmp( jsonStr( it, "id", "" ), t_id ) ) return it;
  }
  return NULL;
}

static void test_descriptor( void ) {

  drv_model_t * m = load( "{'driver':1,'id':'tt','version':'1.2.3','name':'T','summary':'S','category':'sensor','vendor':'V',"
                          "'links':{'product':'https://x.test/p'},'i2c':{'addr':['0x44','0x46'],'aux':['0x0C'],'speed':100000,'current_ma':3},"
                          "'params':[{'id':'p','name':'P','type':'num','default':1,'min':0,'max':5,'live':true}],"
                          "'outputs':[{'id':'t','name':'T','type':'num','unit':'°C','decimals':1,'widget':'thermo'},"
                          "{'id':'raw','name':'Raw','type':'num','expert':true}],"
                          "'dashboard':{'widget':'imu','ports':{'pitch':'t'}},'init':[]}",
                          false, NULL );
  TEST_ASSERT_NOT_NULL_MESSAGE( m, m_problems.count ? m_items[0].msg : "?" );
  const cJSON * d = m->descriptor;
  TEST_ASSERT_EQUAL_STRING( "T", jsonStr( d, "name", "" ) );
  TEST_ASSERT_EQUAL_STRING( "device", jsonStr( d, "category", "" ) );
  const cJSON * drv = cJSON_GetObjectItem( d, "driver" );
  TEST_ASSERT_EQUAL_STRING( "tt", jsonStr( drv, "id", "" ) );
  TEST_ASSERT_EQUAL_STRING( "1.2.3", jsonStr( drv, "version", "" ) );
  TEST_ASSERT_EQUAL_STRING( "sensor", jsonStr( drv, "kind", "" ) );
  TEST_ASSERT_EQUAL_STRING( "V", jsonStr( drv, "vendor", "" ) );
  TEST_ASSERT_EQUAL_STRING( "https://x.test/p", jsonStr( cJSON_GetObjectItem( drv, "links" ), "product", "" ) );
  const cJSON * i2c = cJSON_GetObjectItem( drv, "i2c" );
  TEST_ASSERT_EQUAL_INT( 2, cJSON_GetArraySize( cJSON_GetObjectItem( i2c, "addr" ) ) );
  TEST_ASSERT_EQUAL_STRING( "0x0C", cJSON_GetArrayItem( cJSON_GetObjectItem( i2c, "aux" ), 0 )->valuestring );
  TEST_ASSERT_EQUAL_DOUBLE( 3, jsonNum( i2c, "current_ma", 0 ) );
  TEST_ASSERT_NULL( cJSON_GetObjectItem( i2c, "speed" ) );
  const cJSON * params = cJSON_GetObjectItem( d, "params" );
  TEST_ASSERT_EQUAL_INT( 3, cJSON_GetArraySize( params ) );  // p, addr, mux_ch (no text_size: not a display)
  const cJSON * addr = findById( params, "addr" );
  TEST_ASSERT_EQUAL_STRING( "addr", jsonStr( addr, "type", "" ) );
  TEST_ASSERT_EQUAL_STRING( "0x44", jsonStr( addr, "default", "" ) );
  TEST_ASSERT_TRUE( jsonBool( addr, "rebuild", false ) );
  TEST_ASSERT_TRUE( jsonBool( addr, "expert", false ) );
  TEST_ASSERT_EQUAL_STRING( "0x46", jsonStr( cJSON_GetArrayItem( cJSON_GetObjectItem( addr, "options" ), 1 ), "v", "" ) );
  const cJSON * mux = findById( params, "mux_ch" );
  TEST_ASSERT_EQUAL_DOUBLE( -1, jsonNum( mux, "default", 0 ) );
  TEST_ASSERT_EQUAL_INT( 5, cJSON_GetArraySize( cJSON_GetObjectItem( mux, "options" ) ) );
  TEST_ASSERT_TRUE( jsonBool( mux, "expert", false ) );
  TEST_ASSERT_FALSE( jsonBool( findById( params, "p" ), "expert", false ) );
  TEST_ASSERT_TRUE( jsonBool( findById( params, "p" ), "live", false ) );
  const cJSON * res = cJSON_GetObjectItem( d, "resources" );
  TEST_ASSERT_EQUAL_INT( 2, cJSON_GetArraySize( res ) );
  TEST_ASSERT_EQUAL_STRING( "i2c:{mux_ch}:{addr}", cJSON_GetArrayItem( res, 0 )->valuestring );
  TEST_ASSERT_EQUAL_STRING( "i2c:{mux_ch}:0x0C", cJSON_GetArrayItem( res, 1 )->valuestring );
  TEST_ASSERT_EQUAL_STRING( "imu", jsonStr( cJSON_GetObjectItem( d, "dashboard" ), "widget", "" ) );
  const cJSON * out = cJSON_GetArrayItem( cJSON_GetObjectItem( d, "outputs" ), 0 );
  TEST_ASSERT_EQUAL_STRING( "°C", jsonStr( out, "unit", "" ) );
  TEST_ASSERT_EQUAL_STRING( "thermo", jsonStr( out, "widget", "" ) );
  TEST_ASSERT_FALSE( jsonBool( out, "expert", false ) );
  TEST_ASSERT_TRUE( jsonBool( cJSON_GetArrayItem( cJSON_GetObjectItem( d, "outputs" ), 1 ), "expert", false ) );
  drvModelFree( m );
}

static void test_display_descriptor_and_layout( void ) {

  drv_model_t * m = load( "{" H "," DISPLAY ",'params':[{'id':'contrast','name':'C','type':'num','default':9,'live':true}],"
                          "'init':[],'write':{'ops':[{'w':'00 81 {contrast}'}]}}",
                          true, NULL );
  TEST_ASSERT_NOT_NULL_MESSAGE( m, m_problems.count ? m_items[0].msg : "?" );
  TEST_ASSERT_TRUE( m->isDisplay );
  TEST_ASSERT_EQUAL_UINT16( 128, m->display.width );
  TEST_ASSERT_EQUAL_UINT16( 32, m->display.height );
  TEST_ASSERT_EQUAL_UINT8( 10, m->display.maxFps );  // default
  // Four screens of four text slots and a bar, then show and on (drv_display.h).
  TEST_ASSERT_EQUAL_UINT8( 22, m->inCount );
  TEST_ASSERT_EQUAL_STRING( "line1", m->inputs[0].id );
  TEST_ASSERT_EQUAL_STRING( "bar", m->inputs[4].id );
  TEST_ASSERT_EQUAL_STRING( "s2_1", m->inputs[5].id );
  TEST_ASSERT_EQUAL_STRING( "s4_bar", m->inputs[19].id );
  TEST_ASSERT_EQUAL_STRING( "show", m->inputs[20].id );
  TEST_ASSERT_EQUAL_DOUBLE( 1, m->inputs[20].def );
  TEST_ASSERT_EQUAL_STRING( "on", m->inputs[21].id );
  TEST_ASSERT_EQUAL_DOUBLE( 1, m->inputs[21].def );
  TEST_ASSERT_TRUE( isnan( m->inputs[4].def ) );
  TEST_ASSERT_EQUAL_UINT32( 14, m->worstMs[DRV_SEQ_FLUSH] );  // 16 transactions of 34 bytes at 400 kHz: 0.865 ms each
  TEST_ASSERT_EQUAL_UINT32( 50000, m->minBusHz );              // 99.5 ms at 50 kHz still fits the 100 ms budget
  const cJSON * d = m->descriptor;
  TEST_ASSERT_NOT_NULL( findById( cJSON_GetObjectItem( d, "params" ), "text_size" ) );
  TEST_ASSERT_EQUAL_STRING( "display", jsonStr( cJSON_GetObjectItem( d, "dashboard" ), "widget", "" ) );
  TEST_ASSERT_EQUAL_DOUBLE( 128, jsonNum( cJSON_GetObjectItem( cJSON_GetObjectItem( d, "driver" ), "display" ), "width", 0 ) );
  const cJSON * inputs = cJSON_GetObjectItem( d, "inputs" );
  const cJSON * params = cJSON_GetObjectItem( d, "params" );
  TEST_ASSERT_EQUAL_STRING( "text", jsonStr( findById( inputs, "line1" ), "type", "" ) );
  // Screen 1 offers what fits 32 pixels and starts as Four lines; screens 2–4 start unused.
  const cJSON * screen1 = findById( params, "screen1" );
  TEST_ASSERT_EQUAL_STRING( "lines", jsonStr( screen1, "default", "" ) );
  char * opts = cJSON_PrintUnformatted( cJSON_GetObjectItem( screen1, "options" ) );
  TEST_ASSERT_NOT_NULL( strstr( opts, "\"big\"" ) );
  TEST_ASSERT_NULL( strstr( opts, "\"gauge\"" ) );  // needs 64 pixels
  TEST_ASSERT_NULL( strstr( opts, "\"none\"" ) );
  cJSON_free( opts );
  TEST_ASSERT_EQUAL_STRING( "none", jsonStr( findById( params, "screen2" ), "default", "" ) );
  TEST_ASSERT_EQUAL_STRING( "screen2", jsonStr( cJSON_GetObjectItem( findById( params, "screen3" ), "show_if" ), "param", "" ) );
  // A slot is shown while its screen uses it, and named for what it shows there.
  const cJSON * line2 = findById( inputs, "line2" );
  char *        is    = cJSON_PrintUnformatted( cJSON_GetObjectItem( cJSON_GetObjectItem( line2, "show_if" ), "is" ) );
  TEST_ASSERT_EQUAL_STRING( "[\"lines\",\"two\"]", is );
  cJSON_free( is );
  const cJSON * line1 = findById( inputs, "line1" );
  TEST_ASSERT_EQUAL_STRING( "Number", jsonStr( line1, "name", "" ) );
  const cJSON * by = cJSON_GetObjectItem( cJSON_GetObjectItem( line1, "names" ), "by" );
  TEST_ASSERT_EQUAL_STRING( "Line 1", jsonStr( by, "lines", "" ) );
  TEST_ASSERT_EQUAL_STRING( "Text", jsonStr( by, "icon", "" ) );
  TEST_ASSERT_EQUAL_STRING( "2 · Number 2", jsonStr( cJSON_GetObjectItem( cJSON_GetObjectItem( findById( inputs, "s2_2" ), "names" ), "by" ), "two", "" ) );
  TEST_ASSERT_EQUAL_STRING( "%", jsonStr( findById( inputs, "s3_bar" ), "unit", "" ) );
  TEST_ASSERT_EQUAL_STRING( "screen2", jsonStr( cJSON_GetObjectItem( findById( inputs, "show" ), "show_if" ), "param", "" ) );
  drvModelFree( m );

  // The screens take most parameters: a display driver declares at most kDrvDispOwnMax, none named like an input.
  m = load( "{" H "," DISPLAY ",'params':[{'id':'a','name':'A','type':'num','default':1},{'id':'b','name':'B','type':'num','default':1},"
            "{'id':'c','name':'C','type':'num','default':1},{'id':'d','name':'D','type':'num','default':1},{'id':'e','name':'E','type':'num','default':1}],'init':[]}",
            false, NULL );
  TEST_ASSERT_NULL( m );
  TEST_ASSERT_NOT_NULL( strstr( m_items[0].msg, "at most 4 parameters" ) );
  m = load( "{" H "," DISPLAY ",'params':[{'id':'show','name':'S','type':'num','default':1}],'init':[]}", false, NULL );
  TEST_ASSERT_NULL( m );
  m = load( "{" H "," DISPLAY ",'params':[{'id':'screen1','name':'S','type':'num','default':1}],'init':[]}", false, NULL );
  TEST_ASSERT_NULL( m );
}

// fb_pages counts in "page"; when an earlier op already made "page" a local (or it is an output) the op must use that
// slot, not the next free one (which would write past the instance's number slots).
static void test_fb_pages_slot_is_resolved_by_name( void ) {

  static const char * const kFlush[] = {
    "[{'set':{'page':'0'}},{'fb_pages':{'cmd':'00 {0xB0 + page}','prefix':'40','chunk':32}}]",
    "[{'fb_pages':{'cmd':'00 {0xB0 + page}','prefix':'40','chunk':32}},{'set':{'page':'page'}}]",
  };
  for ( size_t k = 0; k < sizeof kFlush / sizeof kFlush[0]; ++k ) {

    char json[600];
    snprintf( json, sizeof json, "{" H ",'display':{'width':128,'height':32,'flush':%s},'init':[]}", kFlush[k] );
    drv_model_t * m = load( json, false, NULL );
    TEST_ASSERT_NOT_NULL_MESSAGE( m, m_problems.count ? m_items[0].msg : "?" );
    TEST_ASSERT_EQUAL_UINT8( 1, m->localCount );
    const drv_op_t * pages = NULL;
    for ( uint16_t j = 0; j < m->opCount; ++j ) {

      pages = DRV_OP_FB_PAGES == m->ops[j].kind ? &m->ops[j] : pages;
    }
    TEST_ASSERT_NOT_NULL( pages );
    TEST_ASSERT_EQUAL_UINT8( m->localBase, pages->slot );
    TEST_ASSERT_TRUE( pages->slot < m->slotCount );
    drvModelFree( m );
  }
}

// A full 128×64 frame (32 transactions of 34 bytes) needs 101 ms at 100 kHz: the driver fits its budget only at
// 400 kHz or faster, which configurations learn from the `i2c_speed` warning.
static void test_slowest_bus_of_a_large_display( void ) {

  drv_model_t * m = load( "{" H ",'display':{'width':128,'height':64,'flush':[{'w':'00 21 00 7F'},{'fb':{'prefix':'40','chunk':32}}]},"
                          "'init':[]}", false, NULL );
  TEST_ASSERT_NOT_NULL_MESSAGE( m, m_problems.count ? m_items[0].msg : "?" );
  TEST_ASSERT_EQUAL_UINT32( 28, m->worstMs[DRV_SEQ_FLUSH] );
  TEST_ASSERT_EQUAL_UINT32( 400000, m->minBusHz );
  drvModelFree( m );
  // at its own (lower) speed the same frame breaks the budget at load time
  load( "{'driver':1,'id':'tt','version':'1.0.0','name':'T','summary':'S','category':'display','i2c':{'addr':['0x3C'],"
        "'speed':100000},'display':{'width':128,'height':64,'flush':[{'fb':{'prefix':'40','chunk':32}}]},'init':[]}", false, NULL );
  TEST_ASSERT_TRUE( problemsHasRule( &m_problems, "driver" ) );
  TEST_ASSERT_NOT_NULL_MESSAGE( strstr( m_items[0].msg, "at 100 kHz" ), m_items[0].msg );
}

// Every allocation of a load may fail: the load then fails with a problem and frees everything; it never returns a
// model with a missing expression or template (whose index the executor would follow).
static void test_out_of_memory_at_every_allocation( void ) {

  char * text = graphEnvJson( "{" H ",'outputs':[{'id':'o','name':'O','type':'num'}],'vars':{'acc':1},"
                              "'seq':{'px':[{'w':'0E {acc + 1}'}]},'init':[{'w':'01 {acc}'},{'writes':['02','03 {acc * 2}']}],"
                              "'poll':{'every_ms':100,'ops':[{'r':2,'to':'d'},{'set':{'o':'u16be(d, 0) / 2','acc':'acc + 1'}},"
                              "{'if':'o > 3','then':[{'call':'px'}]}]}}" );
  drv_model_t * ref = NULL;
  TEST_ASSERT_EQUAL( ERR_OK, drvLoad( text, strlen( text ), false, &ref, &m_problems ) );
  int32_t live   = memLiveBlocks();
  bool    loaded = false;
  for ( int32_t n = 0; n < 2000 && !loaded; ++n ) {

    drv_model_t * m = NULL;
    problemsClear( &m_problems );
    halHostFailAllocAfter( n );
    err_t err = drvLoad( text, strlen( text ), false, &m, &m_problems );
    halHostFailAllocAfter( -1 );
    if ( ERR_OK != err ) {

      char why[48];
      snprintf( why, sizeof why, "allocation %d failed", (int)n );
      TEST_ASSERT_EQUAL_INT32_MESSAGE( live, memLiveBlocks(), why );  // nothing leaked
      TEST_ASSERT_NULL( m );
      TEST_ASSERT_EQUAL_MESSAGE( ERR_NO_MEMORY, err, why );
      TEST_ASSERT_EQUAL_UINT16( 1, m_problems.count );
      TEST_ASSERT_NOT_NULL( strstr( m_problems.items[0].msg, "memory" ) );
      continue;
    }
    TEST_ASSERT_EQUAL_UINT16( ref->exprCount, m->exprCount );
    TEST_ASSERT_EQUAL_UINT16( ref->tplCount, m->tplCount );
    TEST_ASSERT_EQUAL_UINT16( ref->opCount, m->opCount );
    drvModelFree( m );
    loaded = true;
  }
  TEST_ASSERT_TRUE( loaded );
  drvModelFree( ref );
  memFree( text );
}

static void test_versions( void ) {

  TEST_ASSERT_TRUE( drvVersionValid( "1.0.0" ) );
  TEST_ASSERT_TRUE( drvVersionValid( "10.20.30-beta.1" ) );
  TEST_ASSERT_FALSE( drvVersionValid( "1.0" ) );
  TEST_ASSERT_FALSE( drvVersionValid( "01.0.0" ) );
  TEST_ASSERT_FALSE( drvVersionValid( "1.0.0.0" ) );
  TEST_ASSERT_FALSE( drvVersionValid( "" ) );
  TEST_ASSERT_TRUE( drvVersionCompare( "1.0.1", "1.0.0" ) > 0 );
  TEST_ASSERT_TRUE( drvVersionCompare( "1.10.0", "1.9.9" ) > 0 );
  TEST_ASSERT_TRUE( drvVersionCompare( "2.0.0", "10.0.0" ) < 0 );
  TEST_ASSERT_EQUAL_INT( 0, drvVersionCompare( "1.2.3", "1.2.3" ) );
  TEST_ASSERT_TRUE( drvVersionCompare( "1.0.0-rc.1", "1.0.0" ) < 0 );
  TEST_ASSERT_TRUE( drvVersionCompare( "1.0.0", "1.0.0-rc.1" ) > 0 );
  TEST_ASSERT_TRUE( drvVersionCompare( "bad", "0.0.1" ) < 0 );
}

static void test_tests_are_kept_on_request( void ) {

  drv_model_t * m = load( "{" H ",'init':[],'tests':[{'name':'a','expect':{}}]}", true, NULL );
  TEST_ASSERT_NOT_NULL( m );
  TEST_ASSERT_EQUAL_INT( 1, cJSON_GetArraySize( m->tests ) );
  drvModelFree( m );
  m = load( "{" H ",'init':[],'tests':[{'name':'a','expect':{}}]}", false, NULL );
  TEST_ASSERT_NULL( m->tests );
  drvModelFree( m );
}

int main( void ) {

  UNITY_BEGIN();
  RUN_TEST( test_every_check_reports_its_path );
  RUN_TEST( test_too_large_and_null_problems );
  RUN_TEST( test_model_of_a_valid_driver );
  RUN_TEST( test_descriptor );
  RUN_TEST( test_display_descriptor_and_layout );
  RUN_TEST( test_fb_pages_slot_is_resolved_by_name );
  RUN_TEST( test_slowest_bus_of_a_large_display );
  RUN_TEST( test_out_of_memory_at_every_allocation );
  RUN_TEST( test_versions );
  RUN_TEST( test_tests_are_kept_on_request );
  return UNITY_END();
}
