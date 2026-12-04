// code_env.c – Test code packages (see code_env.h). The package functions are native code against caznic_driver.h,
// as a package's sources would be; they run on the current instance of drv_native and keep their state in statics.
#include "code_env.h"

#include <stdio.h>
#include <string.h>

#include "base/codec.h"
#include "base/mem.h"
#include "caznic_driver.h"
#include "driver/drv_code.h"
#include "driver/drv_load.h"
#include "driver/drv_native.h"
#include "graph/catalog.h"
#include "test_env.h"
#include "unity.h"

code_env_t g_codeEnv;

// ---------------------------------------------------------------- shared faults

// Input "mode" of t_flap and t_trap: 1 traps (an output index out of range), 2 uses 160 ms of import time (the poll
// budget is 150 ms), 3 returns CZ_ERR_RANGE. Returns what the poll returns, CZ_OK to go on.
static int fault( float t_mode ) {

  int mode = (int)t_mode;
  if ( 1 == mode ) {

    cz_out( 99, 0 );
  }
  for ( int k = 0; 2 == mode && k < 8; ++k ) {

    cz_delay_us( 20000 );
  }
  return 3 == mode ? CZ_ERR_RANGE : CZ_OK;
}

// ---------------------------------------------------------------- t_flap

enum { kFlapPos = 0, kFlapMode = 1, kFlapAt = 0, kFlapArmed = 1 };

static int send2( uint8_t t_a, uint8_t t_b ) {

  uint8_t w[2] = { t_a, t_b };
  return cz_i2c_write( w, 2 );
}

static int flapInit( void ) {

  g_codeEnv.calls[VM_FN_INIT]++;
  return send2( 0x00, 0x20 );
}

static int flapWrite( void ) {

  g_codeEnv.calls[VM_FN_WRITE]++;
  return send2( 0x06, (uint8_t)cz_in( kFlapPos ) );
}

static int flapPoll( void ) {

  g_codeEnv.calls[VM_FN_POLL]++;
  float mode = cz_in( kFlapMode );
  int   r    = fault( mode );
  if ( r >= 0 && 4 == (int)mode ) {

    r = send2( 0x09, 0x01 );  // a poll that sends: refused while held
  }
  uint8_t reg = 0x07, v = 0;
  if ( r >= 0 ) {

    r = cz_i2c_write_read( &reg, 1, &v, 1 );  // a register read goes on while held
  }
  if ( r < 0 ) {

    return r;
  }
  cz_out( kFlapAt, v );
  cz_out_bool( kFlapArmed, cz_armed() );
  return CZ_OK;
}

static void flapStop( void ) {

  g_codeEnv.calls[VM_FN_STOP]++;
  send2( 0x00, 0x10 );
}

static int flapSafe( void ) {

  g_codeEnv.calls[VM_FN_SAFE]++;
  return send2( 0xFE, 0x01 );  // drv_safe may send while held
}

// ---------------------------------------------------------------- t_trap, t_store

static float m_trapN;
static float m_storeCount;

static int trapInit( void ) {

  g_codeEnv.trapInits++;
  m_trapN = 0;
  cz_log( "started" );
  return CZ_OK;
}

static int trapPoll( void ) {

  float mode = cz_in( 0 );
  int   r    = fault( mode );
  if ( r < 0 ) {

    return r;
  }
  if ( 5 == (int)mode ) {

    cz_log( "poll" );
  }
  m_trapN += 1;
  cz_out( 0, m_trapN );
  return CZ_OK;
}

static int storeInit( void ) {

  int32_t last = 0;
  m_storeCount = 0;
  if ( (int)sizeof last == cz_store_get( "last", &last, sizeof last ) ) {

    cz_out( 1, (float)last );
  }
  else {

    cz_out_invalid( 1 );
  }
  return CZ_OK;
}

static int storePoll( void ) {

  m_storeCount += 1;
  cz_out( 0, m_storeCount );
  return CZ_OK;
}

static void storeStop( void ) {

  int32_t n = (int32_t)m_storeCount;
  cz_store_set( "last", &n, sizeof n );
}

// ---------------------------------------------------------------- t_opi, t_ops, t_opu: the hold table

static void opsBegin( void ) {

  g_codeEnv.opsCount = 0;
  g_codeEnv.armed    = cz_armed();
}

static void opsNote( int32_t t_r ) {

  if ( g_codeEnv.opsCount < kCodeEnvOps ) {

    g_codeEnv.ops[g_codeEnv.opsCount++] = t_r;
  }
}

static int opiRun( void ) {

  uint8_t w[2] = { 0x01, 0x02 }, r[1];
  opsBegin();
  opsNote( cz_i2c_write( w, 1 ) );                   // 0 a write
  opsNote( cz_i2c_read( r, 1 ) );                    // 1 a read
  opsNote( cz_i2c_write_read( w, 1, r, 1 ) );        // 2 register select, then a read
  opsNote( cz_i2c_write_read( w, 2, r, 1 ) );        // 3 two bytes before the read: may command
  opsNote( cz_i2c_write_read( w, 1, r, 0 ) );        // 4 nothing read: a write
  opsNote( cz_i2c_aux( 0x41, w, 1, r, 1 ) );         // 5 aux register read
  opsNote( cz_i2c_aux( 0x41, w, 2, NULL, 0 ) );      // 6 aux write
  opsNote( cz_i2c_aux( 0x41, NULL, 0, r, 1 ) );      // 7 aux read
  return CZ_OK;
}

static int opsRun( void ) {

  uint8_t tx[2] = { 0x01, 0x02 }, rx[2];
  opsBegin();
  opsNote( cz_spi_transfer( tx, rx, 2, 0 ) );    // 0 full duplex
  opsNote( cz_spi_transfer( tx, NULL, 2, 0 ) );  // 1 a write
  opsNote( cz_spi_transfer( NULL, rx, 2, 0 ) );  // 2 a read (zeros go out)
  return CZ_OK;
}

static int opuRun( void ) {

  static const uint8_t kAt[2] = { 'A', 'T' };
  uint8_t              buf[4];
  opsBegin();
  opsNote( cz_uart_write( kAt, 2 ) );              // 0 a write
  opsNote( cz_uart_read( buf, sizeof buf, 10 ) );  // 1 a read
  opsNote( cz_uart_available() );                  // 2 bytes waiting
  return CZ_OK;
}

// ---------------------------------------------------------------- t_spix, t_uartx

static int spixInit( void ) {

  static const uint8_t kId = 0x9F;
  uint8_t              r[2];
  int                  e = cz_spi_transfer( &kId, NULL, 1, CZ_SPI_KEEP_CS );
  e                      = e < 0 ? e : cz_spi_transfer( NULL, r, 2, 0 );
  return e < 0 ? e : 0xEF == r[0] ? CZ_OK : CZ_ERR_CHECK;
}

static int spixPoll( void ) {

  uint8_t tx[2] = { 0x01, 0x00 }, rx[2];
  int     e     = cz_spi_transfer( tx, rx, 2, 0 );
  if ( e < 0 ) {

    return e;
  }
  cz_out( 0, rx[1] );
  return CZ_OK;
}

static int uartxInit( void ) {

  static const uint8_t kAt[3] = { 'A', 'T', '\r' };
  return cz_uart_write( kAt, 3 );
}

static int uartxPoll( void ) {

  static const uint8_t kQ = '?';
  uint8_t              buf[8] = { 0 };
  int                  e      = cz_uart_write( &kQ, 1 );
  if ( e < 0 ) {

    return e;
  }
  int avail = cz_uart_available();
  int n     = cz_uart_read( buf, sizeof buf, 50 );
  if ( n < 0 ) {

    return n;
  }
  cz_out( 0, (float)avail );
  cz_out( 1, (float)n );
  cz_out( 2, buf[0] );
  return CZ_OK;
}

// ---------------------------------------------------------------- manifests

#define CODE "'code':{'abi':1,'wasm_sha256':'SHA'},"
#define HEAD( id, name ) "{'driver':1,'id':'" id "','version':'1.0.0','name':'" name "','summary':'Test package',"
#define LOGIC "'bus':'none','category':'logic','period_ms':20,"

static const char kFlap[] =
  HEAD( "t_flap", "Flap" ) "'bus':'i2c','i2c':{'addr':['0x40'],'aux':['0x41']},'category':'actuator','period_ms':20,"
  "'write':{'min_ms':0},'params':[{'id':'off','name':'Off','type':'num','default':16}],"
  "'inputs':[{'id':'pos','name':'Pos','type':'num','default':5},{'id':'mode','name':'Mode','type':'num','default':0}],"
  "'outputs':[{'id':'at','name':'At','type':'num'},{'id':'armed','name':'Armed','type':'bool'}],"
  "'actuator':{'moves':'the flap','safe':['FD {off}']}," CODE
  "'tests':[{'name':'moves','init':['w 00 20'],'inputs':{'pos':5},'write':['w 06 05'],'poll':['w 07','r 2A'],"
  "'expect':{'at':42,'armed':true},'safe':['w FD 10','w FE 01']}]}";

static const char kTrap[] =
  HEAD( "t_trap", "Trap" ) LOGIC "'inputs':[{'id':'mode','name':'Mode','type':'num','default':0}],"
  "'outputs':[{'id':'n','name':'N','type':'num'}]," CODE
  "'tests':[{'name':'counts','steps':[{'after_ms':40,'expect':{'n':2}},{'after_ms':0,'expect':{'n':2}}]}]}";

static const char kStore[] =
  HEAD( "t_store", "Store" ) LOGIC
  "'outputs':[{'id':'count','name':'Count','type':'num'},{'id':'last','name':'Last','type':'num'}]," CODE
  "'tests':[{'name':'starts empty','steps':[{'after_ms':60,'expect':{'count':3,'last':null}}]}]}";

#define OPS_TAIL "'category':'actuator','period_ms':20,'actuator':{'moves':'the test rig','safe':['FD 00']}," CODE \
                 "'tests':[{'name':'holds','safe':['w FD 00']}]}"

static const char kOpi[] = HEAD( "t_opi", "Ops I2C" ) "'bus':'i2c','i2c':{'addr':['0x40'],'aux':['0x41']}," OPS_TAIL;
static const char kOps[] =
  HEAD( "t_ops", "Ops SPI" ) "'bus':'spi','spi':{'hz':1000000,'mode':0,'cs':'io10','current_ma':2}," OPS_TAIL;
static const char kOpu[] =
  HEAD( "t_opu", "Ops UART" ) "'bus':'uart','uart':{'baud':9600,'format':'8N1','current_ma':60}," OPS_TAIL;

static const char kSpix[] =
  HEAD( "t_spix", "SPI sensor" ) "'bus':'spi','spi':{'hz':1000000,'mode':0,'cs':'io10','current_ma':2},"
  "'category':'sensor','period_ms':100,'outputs':[{'id':'v','name':'V','type':'num'}]," CODE
  "'tests':[{'name':'reads','init':['w 9F','r EF 40'],'poll':['x 01 00','r 00 2A'],'expect':{'v':42}}]}";

static const char kUartx[] =
  HEAD( "t_uartx", "UART sensor" ) "'bus':'uart','uart':{'baud':9600,'format':'8N1','current_ma':60},"
  "'category':'sensor','period_ms':100,'outputs':[{'id':'avail','name':'Avail','type':'num'},"
  "{'id':'got','name':'Got','type':'num'},{'id':'first','name':'First','type':'num'}]," CODE
  "'tests':[{'name':'answers','init':['tx 41 54 0D'],'poll':['tx 3F','rx 4F 4B'],"
  "'expect':{'avail':2,'got':2,'first':79}},"
  "{'name':'silent','init':['tx 41 54 0D'],'poll':['tx 3F','rx'],'expect':{'avail':0,'got':0,'first':0}}]}";

#define MINI( id )                                                                                     \
  HEAD( id, "Mini" ) LOGIC "'outputs':[{'id':'o','name':'O','type':'num'}]," CODE \
  "'tests':[{'name':'t','steps':[{'after_ms':0}]}]}"

typedef struct {
  const char *     id;
  const char *     text;  // single quotes, SHA for the module's hash
  drv_native_fns_t fns;
} pkg_def_t;

static const pkg_def_t kDefs[] = {
  { "t_flap", kFlap, { .init = flapInit, .poll = flapPoll, .write = flapWrite, .stop = flapStop, .safe = flapSafe } },
  { "t_trap", kTrap, { .init = trapInit, .poll = trapPoll } },
  { "t_store", kStore, { .init = storeInit, .poll = storePoll, .stop = storeStop } },
  { "t_opi", kOpi, { .poll = opiRun, .safe = opiRun } },
  { "t_ops", kOps, { .poll = opsRun, .safe = opsRun } },
  { "t_opu", kOpu, { .poll = opuRun, .safe = opuRun } },
  { "t_spix", kSpix, { .init = spixInit, .poll = spixPoll } },
  { "t_uartx", kUartx, { .init = uartxInit, .poll = uartxPoll } },
  { "t_l1", MINI( "t_l1" ), { 0 } },
  { "t_l2", MINI( "t_l2" ), { 0 } },
  { "t_l3", MINI( "t_l3" ), { 0 } },
  { "t_l4", MINI( "t_l4" ), { 0 } },
  { "t_l5", MINI( "t_l5" ), { 0 } },
  { "t_l6", MINI( "t_l6" ), { 0 } },
  { "t_l7", MINI( "t_l7" ), { 0 } },
};

enum { kDefCount = sizeof kDefs / sizeof kDefs[0], kTextCap = 2048, kModuleCap = 40 };

static drv_native_pkg_t m_pkgs[kDefCount];
static char             m_text[kDefCount][kTextCap];
static uint8_t          m_module[kDefCount][kModuleCap];
static size_t           m_moduleLen[kDefCount];

static int defIndex( const char * t_id ) {

  for ( int k = 0; k < kDefCount; ++k ) {

    if ( 0 == strcmp( kDefs[k].id, t_id ) ) {

      return k;
    }
  }
  return -1;
}

// The module stand-in is the wasm magic and version followed by the id; the manifest gets its hash.
static void build( int t_k ) {

  static const uint8_t kMagic[8] = { 0x00, 0x61, 0x73, 0x6D, 0x01, 0x00, 0x00, 0x00 };
  const char *         id        = kDefs[t_k].id;
  memcpy( m_module[t_k], kMagic, sizeof kMagic );
  memcpy( m_module[t_k] + sizeof kMagic, id, strlen( id ) );
  m_moduleLen[t_k] = sizeof kMagic + strlen( id );
  char hex[kSha256Hex + 1];
  codecSha256Hex( m_module[t_k], m_moduleLen[t_k], hex );
  const char * s   = kDefs[t_k].text;
  char *       out = m_text[t_k];
  size_t       n   = 0;
  while ( *s && n + kSha256Hex + 1 < kTextCap ) {

    if ( 0 == strncmp( s, "SHA", 3 ) ) {

      memcpy( out + n, hex, kSha256Hex );
      n += kSha256Hex;
      s += 3;
      continue;
    }
    out[n++] = '\'' == *s ? '"' : *s;
    s++;
  }
  out[n] = 0;
  TEST_ASSERT_EQUAL_CHAR_MESSAGE( 0, *s, "a test manifest does not fit kTextCap" );
  m_pkgs[t_k] = ( drv_native_pkg_t ){ .id = id, .manifest = out, .manifestLen = n, .dir = "", .extra = true,
                                      .fns = kDefs[t_k].fns };
}

void codeEnvSetUp( void ) {

  memset( &g_codeEnv, 0, sizeof g_codeEnv );
  drvNativeClearAdded();
  for ( int k = 0; k < kDefCount; ++k ) {

    build( k );
    if ( k < 8 ) {  // drvNativeAdd takes 8; the minimal packages are only registered, never run

      TEST_ASSERT_TRUE( drvNativeAdd( &m_pkgs[k] ) );
    }
  }
}

void codeEnvTearDown( void ) { drvNativeClearAdded(); }

const char * codeEnvManifest( const char * t_id ) {

  int k = defIndex( t_id );
  return k >= 0 ? m_text[k] : NULL;
}

const uint8_t * codeEnvModule( const char * t_id, size_t * t_len ) {

  int k  = defIndex( t_id );
  *t_len = k >= 0 ? m_moduleLen[k] : 0;
  return k >= 0 ? m_module[k] : NULL;
}

drv_model_t * codeEnvLoad( const char * t_id, const char * t_text ) {

  char *       file = NULL;
  const char * text = t_text ? t_text : codeEnvManifest( t_id );
  size_t       len  = text ? strlen( text ) : 0;
  if ( !text ) {

    file = testReadFile( "sim/tests/packages/t_sum/driver.json", &len );  // the one package with a real module
    text = file;
  }
  problem_t     items[4];
  problems_t    p;
  drv_model_t * m = NULL;
  problemsInit( &p, items, 4 );
  err_t err = drvLoad( text, len, true, &m, &p );
  memFree( file );
  TEST_ASSERT_EQUAL_MESSAGE( ERR_OK, err, p.count ? items[0].msg : t_id );
  drvModelSetBackend( m, DRV_CODE_NATIVE, 0 );
  return m;
}

static void freeModel( void * t_m ) { drvModelFree( t_m ); }

static void enter( drv_model_t * t_m ) {

  char             type[40];
  problem_t        items[4];
  problems_t       p;
  catalog_driver_t drv = { .type = type, .rev = 1, .vt = &g_drvCodeNodeType, .descriptor = t_m->descriptor,
                           .stateSize = drvCodeStateSize( t_m ), .model = t_m, .freeModel = freeModel,
                           .busMaxHz = t_m->speedHz, .busMinHz = t_m->minBusHz };
  snprintf( type, sizeof type, "drv:%s", t_m->id );
  problemsInit( &p, items, 4 );
  t_m->descriptor = NULL;  // the catalog owns it now
  TEST_ASSERT_EQUAL_MESSAGE( ERR_OK, catalogAddDriver( &drv, &p ), p.count ? items[0].msg : type );
}

void codeEnvRegister( const char * t_id ) { enter( codeEnvLoad( t_id, NULL ) ); }

void codeEnvRegisterAs( const char * t_text, uint8_t t_backend, uint32_t t_bytes ) {

  drv_model_t * m = codeEnvLoad( "?", t_text );
  drvModelSetBackend( m, t_backend, t_bytes );
  enter( m );
}
