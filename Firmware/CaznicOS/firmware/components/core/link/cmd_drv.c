// cmd_drv.c – Drivers (PLAN §6.3 "I2C and drivers", §5.6–5.7): drv.list, drv.read, drv.check, drv.test,
// drv.install (stored in /drv, emits catalog.changed), drv.remove. Code packages (M23 contract §2.8) come with their
// module as a second upload ("wasm"); it is checked against the manifest's hash and, on the VM, loaded once.
#include <stdio.h>
#include <string.h>

#include "base/codec.h"
#include "base/events.h"
#include "base/json.h"
#include "base/log.h"
#include "base/mem.h"
#include "caznic/limits.h"
#include "driver/drv_codevec.h"
#include "driver/drv_load.h"
#include "driver/drv_registry.h"
#include "driver/drv_test.h"
#include "driver/drv_vectors.h"
#include "graph/catalog.h"
#include "link/cmds.h"
#include "link/configs.h"
#include "link/xfer.h"
#include "services/i2cbus.h"
#include "services/kvstore.h"
#include "services/safety.h"
#include "services/storage.h"

enum { kVectorsMax = 24, kListBudget = 1900, kCheckBudget = 1850, kTestBudget = 1850 };

static err_t driverProblems( proto_req_t * t_req, const problems_t * t_problems, err_t t_err ) {

  if ( ERR_INVALID_DRIVER == t_err ) {

    protoSetDetails( t_req, jsonFromProblems( t_problems ) );
    if ( !t_problems->count ) {

      return protoFail( t_req, t_err, "The driver file is invalid" );
    }
    return protoFail( t_req, t_err, "%.100s (%.40s)", t_problems->items[0].msg, t_problems->items[0].path );
  }
  return t_err;
}

static const char * backendName( uint8_t t_backend ) { return DRV_CODE_NATIVE == t_backend ? "native" : "wasm"; }

// ---------------------------------------------------------------- the module of a code package

typedef struct {
  uint8_t * wasm;     // memAlloc block, NULL for declarative drivers
  size_t    len;
  uint8_t   backend;  // drv_backend_t the package runs on here
  char      sha256[kSha256Hex + 1];
} upload_mod_t;

// invalid_driver with one problem at t_path (details as for manifest problems).
static err_t moduleProblem( proto_req_t * t_req, const char * t_path, const char * t_msg ) {

  problem_t  items[1];
  problems_t problems;
  problemsInit( &problems, items, 1 );
  problemSetPath( problemsAdd( &problems, SEV_ERROR, "driver", "%s", t_msg ), t_path, 0 );
  return driverProblems( t_req, &problems, ERR_INVALID_DRIVER );
}

// The module that comes with a code manifest given as x: "wasm" names its upload, required for code packages and
// refused for declarative drivers. Checked against code.wasm_sha256 and, on the VM, loaded once. Errors are reported;
// the caller frees t_u->wasm in any case.
static err_t takeModule( proto_req_t * t_req, const drv_model_t * t_m, upload_mod_t * t_u ) {

  const cJSON * arg = cJSON_GetObjectItemCaseSensitive( t_req->args, "wasm" );
  uint32_t      x   = 0;
  char          msg[kVmMsgMax + 64];
  memset( t_u, 0, sizeof *t_u );
  if ( !t_m->isCode ) {

    return arg ? protoFail( t_req, ERR_BAD_ARGS, "\"wasm\" is for code packages; this driver is declarative" ) : ERR_OK;
  }
  if ( !xferHandleValue( arg, &x ) ) {

    return protoFail( t_req, ERR_BAD_ARGS, "\"wasm\" must be the transfer handle of the package's module" );
  }
  err_t err = cmdTakeUpload( t_req, x, kMaxWasmBytes, (char **)&t_u->wasm, &t_u->len );
  if ( ERR_OK != err ) {

    return err;
  }
  codecSha256Hex( t_u->wasm, t_u->len, t_u->sha256 );
  if ( 0 != strcmp( t_u->sha256, t_m->sha256 ) ) {

    snprintf( msg, sizeof msg, "The module's SHA-256 is %.12s..., code.wasm_sha256 says %.12s...", t_u->sha256, t_m->sha256 );
    return moduleProblem( t_req, "/code/wasm_sha256", msg );
  }
  xferCacheKeep( t_u->wasm, t_u->len );  // a repeated check or test of the same module skips its upload
  t_u->backend = drvRegistryBackend( t_m->id, false );
  if ( DRV_CODE_NONE == t_u->backend ) {

    return protoFail( t_req, ERR_UNSUPPORTED, "This firmware has no VM and \"%.24s\" is not compiled in", t_m->id );
  }
  if ( DRV_CODE_WASM == t_u->backend && !drvCodeVecCheckModule( t_u->wasm, t_u->len, msg, sizeof msg ) ) {

    return moduleProblem( t_req, "/code", msg );
  }
  return ERR_OK;
}

// ---------------------------------------------------------------- drv.list, drv.read

static cJSON * listItem( const drv_record_t * t_r ) {

  cJSON * item = cJSON_CreateObject();
  cJSON_AddStringToObject( item, "id", t_r->id );
  cJSON_AddStringToObject( item, "version", t_r->version );
  cJSON_AddStringToObject( item, "name", t_r->name );
  cJSON_AddStringToObject( item, "category", t_r->kind );
  cJSON_AddStringToObject( item, "source", DRV_SRC_INSTALLED == t_r->source ? "installed" : "bundled" );
  cJSON_AddBoolToObject( item, "in_use", drvRegistryInUse( t_r->id ) );
  if ( DRV_CODE_NONE != t_r->code ) {

    cJSON_AddStringToObject( item, "code", backendName( t_r->code ) );
  }
  if ( t_r->bytes ) {

    cJSON_AddNumberToObject( item, "bytes", t_r->bytes );
  }
  return item;
}

// An array (the shape the app expects); "from" pages through a list longer than one protocol line.
static err_t cmdList( proto_req_t * t_req ) {

  double  from = 0;
  size_t  used = 0;
  cJSON * list = cJSON_CreateArray();
  if ( !protoOptNum( t_req, "from", 0, 1000, &from ) ) {

    cJSON_Delete( list );
    return ERR_BAD_ARGS;
  }
  for ( size_t k = (size_t)from; k < drvRegistryCount(); ++k ) {

    if ( !protoBudgetAdd( list, listItem( drvRegistryAt( k ) ), kListBudget, &used ) ) {

      break;
    }
  }
  protoSetResult( t_req, list );
  return ERR_OK;
}

// part "wasm": the installed module as a download {x, size, crc, sha256}.
static err_t readModule( proto_req_t * t_req, const drv_record_t * t_r ) {

  uint8_t * buf  = NULL;
  size_t    size = 0, len = 0;
  char      hex[kSha256Hex + 1];
  if ( DRV_SRC_INSTALLED != t_r->source || DRV_CODE_WASM != t_r->code ) {

    return protoFail( t_req, ERR_NOT_FOUND, "\"%s\" has no module on the device", t_r->id );
  }
  if ( ERR_OK != storageSizeBin( kStorageDrvDir, t_r->id, ".wasm", &size ) ||
       ERR_OK != storageReadBin( kStorageDrvDir, t_r->id, ".wasm", size, &buf, &len ) ) {

    return protoFail( t_req, ERR_STORAGE, "The stored module of \"%s\" could not be read", t_r->id );
  }
  codecSha256Hex( buf, len, hex );
  err_t err = xferOfferInto( t_req->r, (char *)buf, len );  // takes the buffer
  if ( ERR_OK == err ) {

    cJSON_AddStringToObject( t_req->r, "sha256", hex );
  }
  return ERR_BUSY == err ? protoFail( t_req, err, "Both transfer slots are in use; finish or drop one" ) : err;
}

static err_t cmdRead( proto_req_t * t_req ) {

  const char * id;
  const char * part = "manifest";
  char *       text = NULL;
  size_t       len  = 0;
  if ( !protoArgStr( t_req, "id", &id ) || !protoOptStr( t_req, "part", &part ) ) {

    return ERR_BAD_ARGS;
  }
  if ( 0 != strcmp( part, "manifest" ) && 0 != strcmp( part, "wasm" ) ) {

    return protoFail( t_req, ERR_BAD_ARGS, "\"part\" must be \"manifest\" or \"wasm\"" );
  }
  const drv_record_t * r = drvRegistryFind( id );
  if ( !r ) {

    return protoFail( t_req, ERR_NOT_FOUND, "No driver \"%.24s\"", id );
  }
  if ( 0 == strcmp( part, "wasm" ) ) {

    return readModule( t_req, r );
  }
  if ( DRV_SRC_INSTALLED == r->source ) {

    err_t err = storageRead( kStorageDrvDir, r->id, kMaxDriverBytes, &text, &len );
    if ( ERR_OK != err ) {

      return protoFail( t_req, ERR_STORAGE, "The stored file of \"%s\" could not be read", r->id );
    }
  }
  else if ( r->bundledText && ( text = memAlloc( r->bundledLen + 1, MEM_BIG ) ) ) {

    memcpy( text, r->bundledText, r->bundledLen );
    text[r->bundledLen] = 0;
    len                 = r->bundledLen;
  }
  if ( !text ) {

    return ERR_NO_MEMORY;
  }
  err_t err = xferOfferInto( t_req->r, text, len );
  return ERR_BUSY == err ? protoFail( t_req, err, "Both transfer slots are in use; finish or drop one" ) : err;
}

// ---------------------------------------------------------------- drv.check

// The vectors' results; a code package's run on the back end and with the module of t_o.
static void addVectors( proto_req_t * t_req, const drv_model_t * t_m, drv_codevec_t * t_o, cJSON * t_tests,
                        size_t * t_used, bool * t_ok ) {

  static drv_vector_result_t res[kVectorsMax];  // link task only
  int                        count  = 0;
  int failed = t_m->isCode ? drvCodeVecRun( t_m, t_o, res, kVectorsMax, &count ) : drvVectorsRun( t_m, res, kVectorsMax, &count );
  *t_ok      = *t_ok && 0 == failed;
  for ( int k = 0; k < count && k < kVectorsMax; ++k ) {

    cJSON * one = cJSON_CreateObject();
    cJSON_AddStringToObject( one, "name", res[k].name );
    cJSON_AddBoolToObject( one, "pass", res[k].pass );
    cJSON_AddStringToObject( one, "msg", res[k].msg );
    if ( !protoBudgetAdd( t_tests, one, kCheckBudget, t_used ) ) {

      cJSON_AddTrueToObject( t_req->r, "truncated" );
      break;
    }
  }
}

static cJSON * useJson( const code_use_t * t_use, const bool * t_ran ) {

  cJSON * use = cJSON_CreateObject();
  for ( int fn = 0; fn < VM_FN_COUNT; ++fn ) {

    if ( t_ran[fn] ) {

      cJSON * one = cJSON_AddObjectToObject( use, vmFnName( (vm_fn_t)fn ) );
      cJSON_AddNumberToObject( one, "insns", t_use[fn].insns );
      cJSON_AddNumberToObject( one, "host_ms", t_use[fn].hostUs / 1000.0 );
    }
  }
  return use;
}

// code: {bytes, sha256, exports, use} of a checked package.
static void addCode( proto_req_t * t_req, const upload_mod_t * t_u, const drv_codevec_t * t_o ) {

  cJSON * code    = cJSON_AddObjectToObject( t_req->r, "code" );
  cJSON * exports = cJSON_CreateArray();
  cJSON_AddNumberToObject( code, "bytes", (double)t_u->len );
  cJSON_AddStringToObject( code, "sha256", t_u->sha256 );
  for ( int fn = 0; fn < VM_FN_COUNT; ++fn ) {

    if ( t_o->exports & ( 1u << fn ) ) {

      cJSON_AddItemToArray( exports, cJSON_CreateString( vmFnName( (vm_fn_t)fn ) ) );
    }
  }
  cJSON_AddItemToObject( code, "exports", exports );
  cJSON_AddItemToObject( code, "use", useJson( t_o->use, t_o->ran ) );
}

// A code package's module (errors end the command; "wasm" is refused for a declarative driver) and one instance of
// it for the exports; a package that cannot make one is a problem at /code.
static err_t checkModule( proto_req_t * t_req, const drv_model_t * t_m, upload_mod_t * t_u, drv_codevec_t * t_o,
                          problems_t * t_problems, bool * t_ok ) {

  err_t err = takeModule( t_req, t_m, t_u );
  if ( ERR_OK != err || !t_m->isCode ) {

    return err;
  }
  t_o->backend = t_u->backend;
  t_o->wasm    = t_u->wasm;
  t_o->wasmLen = t_u->len;
  if ( !drvCodeVecOpen( t_m, t_o ) ) {

    problemSetPath( problemsAdd( t_problems, SEV_ERROR, "driver", "%s", t_o->loadMsg ), "/code", 0 );
    *t_ok = false;
  }
  return ERR_OK;
}

static err_t cmdCheck( proto_req_t * t_req ) {

  char *        text;
  size_t        len, used = 0;
  problems_t    problems;
  drv_model_t * m   = NULL;
  upload_mod_t  u   = { 0 };
  drv_codevec_t o   = { 0 };
  err_t         err = cmdTakeDocumentMax( t_req, kMaxDriverBytes, &text, &len );
  if ( ERR_OK != err ) {

    return err;
  }
  cmdProblemsInit( &problems );
  err     = drvLoad( text, len, true, &m, &problems );
  bool ok = ERR_OK == err && 0 == problems.errors;
  memFree( text );
  if ( !ok && !problems.errors ) {

    problemSetPath( problemsAdd( &problems, SEV_ERROR, "driver", "The file could not be loaded (%s)", errName( err ) ), "", 0 );
  }
  err = m ? checkModule( t_req, m, &u, &o, &problems, &ok ) : ERR_OK;
  if ( ERR_OK == err ) {

    cJSON * all   = jsonFromProblems( &problems );
    cJSON * list  = cJSON_CreateArray();
    cJSON * tests = cJSON_CreateArray();
    while ( all && all->child && protoBudgetAdd( list, cJSON_DetachItemViaPointer( all, all->child ), kCheckBudget, &used ) ) {}
    if ( all && all->child ) {

      cJSON_AddTrueToObject( t_req->r, "truncated" );
    }
    cJSON_Delete( all );
    if ( m && ( !m->isCode || o.loaded ) ) {

      addVectors( t_req, m, &o, tests, &used, &ok );
    }
    if ( m && m->isCode ) {

      addCode( t_req, &u, &o );
    }
    cJSON_AddBoolToObject( t_req->r, "ok", ok );
    cJSON_AddItemToObject( t_req->r, "problems", list );
    cJSON_AddItemToObject( t_req->r, "tests", tests );
  }
  memFree( u.wasm );
  drvModelFree( m );
  return err;
}

// ---------------------------------------------------------------- drv.test

// The main address must be free (not protected, no running node on it); the same for the driver's aux addresses.
static err_t checkAddrs( proto_req_t * t_req, const drv_model_t * t_m, uint8_t t_addr, int t_ch ) {

  char owner[kIdMax + 1];
  if ( i2cbusProtected( t_addr ) ) {

    return protoFail( t_req, ERR_REFUSED, "0x%02X is the on-board current sensor or the multiplexer", t_addr );
  }
  for ( int k = -1; k < t_m->auxCount; ++k ) {

    uint8_t a = k < 0 ? t_addr : t_m->aux[k];
    if ( cmdI2cOwner( t_ch, a, owner, sizeof owner ) ) {

      return protoFail( t_req, ERR_IN_USE, "0x%02X belongs to %s%s%s", a, strcmp( owner, "system" ) ? "node \"" : "the ",
                        owner, strcmp( owner, "system" ) ? "\" of the running graph" : "" );
    }
  }
  return ERR_OK;
}

// Where the device sits: addr and mux_ch on I2C, cs on SPI (the driver's default when absent), nothing on UART and
// for code logic.
static bool testArgs( proto_req_t * t_req, const drv_model_t * t_m, drv_test_args_t * t_a ) {

  double polls = 3;
  bool   i2c   = DRV_BUS_I2C == t_m->bus;
  memset( t_a, 0, sizeof *t_a );
  t_a->muxCh = -1;
  if ( ( i2c && ( !cmdArgAddr( t_req, &t_a->addr ) || !cmdArgMuxCh( t_req, &t_a->muxCh ) ) ) ||
       ( DRV_BUS_SPI == t_m->bus && !cmdArgCs( t_req, t_m->spi.cs, &t_a->cs ) ) ||
       !protoOptNum( t_req, "polls", 1, kDrvTestPollsMax, &polls ) || !protoOptBool( t_req, "trace", &t_a->trace ) ) {

    return false;
  }
  t_a->polls  = (int)polls;
  t_a->params = cJSON_GetObjectItemCaseSensitive( t_req->args, "params" );
  t_a->inputs = cJSON_GetObjectItemCaseSensitive( t_req->args, "inputs" );
  return true;
}

// Keeps the array t_key of t_obj within one protocol line together with the rest of the result; *t_lost counts what
// is cut.
static void trimArray( proto_req_t * t_req, cJSON * t_obj, const char * t_key, uint32_t * t_lost ) {

  cJSON * all  = cJSON_DetachItemFromObjectCaseSensitive( t_obj, t_key );
  char *  rest = jsonPrint( t_req->r );
  size_t  used = rest ? strlen( rest ) + 16 : kTestBudget;
  memFree( rest );
  cJSON * kept = cJSON_AddArrayToObject( t_obj, t_key );
  while ( all && all->child && protoBudgetAdd( kept, cJSON_DetachItemViaPointer( all, all->child ), kTestBudget, &used ) ) {}
  while ( all && all->child ) {

    cJSON_Delete( cJSON_DetachItemViaPointer( all, all->child ) );
    ( *t_lost )++;
  }
  cJSON_Delete( all );
}

// The code log first, measured without the trace (its cut lines count as dropped), then the trace (truncated).
static void trimResult( proto_req_t * t_req ) {

  cJSON *  code  = cJSON_GetObjectItemCaseSensitive( t_req->r, "code" );
  cJSON *  trace = cJSON_DetachItemFromObjectCaseSensitive( t_req->r, "trace" );
  uint32_t lost  = 0;
  if ( code ) {

    trimArray( t_req, code, "log", &lost );
    cJSON * dropped = cJSON_GetObjectItemCaseSensitive( code, "log_dropped" );
    cJSON_SetNumberValue( dropped, ( dropped ? dropped->valuedouble : 0 ) + lost );
    lost = 0;
  }
  cJSON_AddItemToObject( t_req->r, "trace", trace ? trace : cJSON_CreateArray() );
  trimArray( t_req, t_req->r, "trace", &lost );
  if ( lost ) {

    cJSON_AddTrueToObject( t_req->r, "truncated" );
  }
}

// The model to test: an uploaded file (x, loaded into RAM only, a code package with its module) or an installed
// driver (id). *t_own is set when the caller must free the model.
static err_t testModel( proto_req_t * t_req, const drv_model_t ** t_m, drv_model_t ** t_own, upload_mod_t * t_u ) {

  const char * id = NULL;
  char *       text;
  size_t       len;
  problems_t   problems;
  *t_own = NULL;
  memset( t_u, 0, sizeof *t_u );
  if ( !protoOptStr( t_req, "id", &id ) ) {

    return ERR_BAD_ARGS;
  }
  if ( id ) {

    *t_m = drvRegistryModel( id );
    return *t_m ? ERR_OK : protoFail( t_req, ERR_NOT_FOUND, "No driver \"%.24s\"", id );
  }
  err_t err = cmdTakeDocumentMax( t_req, kMaxDriverBytes, &text, &len );
  if ( ERR_OK != err ) {

    return err;
  }
  cmdProblemsInit( &problems );
  err = drvLoad( text, len, true, t_own, &problems );  // an actuator's tests run before it may move anything
  memFree( text );
  *t_m = *t_own;
  err  = driverProblems( t_req, &problems, err );
  return ERR_OK == err ? takeModule( t_req, *t_m, t_u ) : err;
}

// An actuator moves on the device only while safety lets it, and an uploaded one only once its test vectors pass
// (proposal §2.5: the safe bytes are proven before they are needed).
static err_t actuatorMayRun( proto_req_t * t_req, const drv_model_t * t_m, const upload_mod_t * t_u ) {

  drv_vector_result_t res;
  drv_codevec_t       o = { .backend = t_u->backend, .wasm = t_u->wasm, .wasmLen = t_u->len };
  if ( !t_m->actuator ) {

    return ERR_OK;
  }
  if ( safetyActuatorsHeld() ) {

    return protoFail( t_req, ERR_REFUSED, "Actuators are held (%s): arm the outputs or reset STOP first",
                      safetyStateName() );
  }
  int k = !t_m->tests ? -1 : t_m->isCode ? drvCodeVecFirstFailure( t_m, &o, &res ) : drvVectorsFirstFailure( t_m, &res );
  if ( k >= 0 ) {

    return protoFail( t_req, ERR_INVALID_DRIVER, "Test \"%.40s\" fails: %.80s. An actuator runs on the device only when its tests pass", res.name, res.msg );
  }
  return ERR_OK;
}

static err_t cmdTest( proto_req_t * t_req ) {

  drv_test_args_t     args;
  const drv_model_t * m;
  drv_model_t *       own;
  upload_mod_t        u;
  err_t               err = testModel( t_req, &m, &own, &u );
  if ( ERR_OK == err && !testArgs( t_req, m, &args ) ) {

    err = ERR_BAD_ARGS;
  }
  if ( ERR_OK == err ) {

    err = actuatorMayRun( t_req, m, &u );
  }
  if ( ERR_OK == err ) {

    err = DRV_BUS_I2C == m->bus ? checkAddrs( t_req, m, args.addr, args.muxCh ) : cmdJ40Free( t_req, m, args.cs );
  }
  if ( ERR_OK == err ) {

    args.wasm    = u.wasm;
    args.wasmLen = u.len;
    args.backend = u.backend;
    err          = drvTestRun( m, &args, t_req->r, t_req->msg, sizeof t_req->msg );
    trimResult( t_req );
  }
  memFree( u.wasm );
  drvModelFree( own );
  return err;
}

// ---------------------------------------------------------------- drv.install, drv.remove

static size_t installedCount( void ) {

  size_t n = 0;
  for ( size_t k = 0; k < drvRegistryCount(); ++k ) {

    n += DRV_SRC_INSTALLED == drvRegistryAt( k )->source;
  }
  return n;
}

// Room for one more installed driver unless t_text replaces an installed one. *t_inUse: the running graph uses the
// version that is about to be replaced (asked before, since the catalog lists the new entry afterwards). *t_code: the
// file is a code package (its manifest has a code block).
static err_t roomFor( proto_req_t * t_req, const char * t_text, size_t t_len, bool * t_inUse, bool * t_code ) {

  cJSON *              doc = jsonParse( t_text, t_len );
  const char *         id  = jsonStr( doc, "id", "" );
  const drv_record_t * r   = drvRegistryFind( id );
  bool                 ok  = ( r && DRV_SRC_INSTALLED == r->source ) || installedCount() < kMaxInstalledDrivers;
  *t_inUse                 = r && drvRegistryInUse( id );
  *t_code                  = NULL != jsonGet( doc, "code" );
  cJSON_Delete( doc );
  return ok ? ERR_OK : protoFail( t_req, ERR_STORAGE, "Up to %d drivers can be installed; remove one first", kMaxInstalledDrivers );
}

// Storage for a module and its manifest with kCodeInstallSlack to spare; the files they replace count as free.
static err_t spaceFor( proto_req_t * t_req, const char * t_id, size_t t_wasm, size_t t_json ) {

  size_t total = 0, used = 0, old = 0, n = 0;
  if ( ERR_OK != storageUsage( &total, &used ) ) {

    return protoFail( t_req, ERR_STORAGE, "The storage could not be read" );
  }
  old += ERR_OK == storageSizeBin( kStorageDrvDir, t_id, ".wasm", &n ) ? n : 0;
  old += ERR_OK == storageSizeBin( kStorageDrvDir, t_id, ".json", &n ) ? n : 0;
  size_t freeBytes = total > used ? total - used + old : old;
  size_t need      = t_wasm + t_json + kCodeInstallSlack;
  if ( freeBytes < need ) {

    return protoFail( t_req, ERR_STORAGE, "Not enough storage: %u bytes needed, %u free", (unsigned)need, (unsigned)freeBytes );
  }
  return ERR_OK;
}

static void announce( proto_req_t * t_req, const char * t_id, bool t_inUse ) {

  eventsPost( EVT_CATALOG_CHANGED, NULL, NULL, (int32_t)catalogHash(), 0 );
  if ( t_inUse ) {

    problem_t  items[4];
    problems_t problems;
    uint32_t   gen = 0;
    problemsInit( &problems, items, 4 );
    bool ok = ERR_OK == configsReload( "driver", &problems, &gen );
    cJSON_AddBoolToObject( t_req->r, "reloaded", ok );
    if ( !ok ) {

      logWrite( HAL_LOG_WARN, "Driver %s: the running graph keeps the old version (%s)", t_id,
                problems.count ? items[0].msg : "reload failed" );
    }
  }
}

// The module of a code package to install (checked like drv.check), with the storage it needs.
static err_t installModule( proto_req_t * t_req, const char * t_text, size_t t_len, bool t_code, upload_mod_t * t_u ) {

  drv_model_t * m = NULL;
  memset( t_u, 0, sizeof *t_u );
  if ( !t_code ) {

    return cJSON_GetObjectItemCaseSensitive( t_req->args, "wasm" )
               ? protoFail( t_req, ERR_BAD_ARGS, "\"wasm\" is for code packages; this driver is declarative" )
               : ERR_OK;
  }
  if ( ERR_OK != drvLoad( t_text, t_len, false, &m, NULL ) ) {

    return ERR_OK;  // drvRegistryInstallCode reports the manifest's problems
  }
  err_t err = takeModule( t_req, m, t_u );
  err       = ERR_OK == err ? spaceFor( t_req, m->id, t_u->len, t_len ) : err;
  drvModelFree( m );
  return err;
}

// Writes the module first and the manifest last: a manifest on the device always has its module (contract §2.11).
static err_t store( proto_req_t * t_req, const char * t_id, const char * t_text, size_t t_len, const upload_mod_t * t_u ) {

  if ( ( t_u->wasm && ERR_OK != storageWriteBin( kStorageDrvDir, t_id, ".wasm", t_u->wasm, t_u->len ) ) ||
       ERR_OK != storageWrite( kStorageDrvDir, t_id, t_text, t_len ) ) {

    return protoFail( t_req, ERR_STORAGE, "\"%s\" runs, but could not be stored and is gone after a reboot", t_id );
  }
  return ERR_OK;
}

static err_t cmdInstall( proto_req_t * t_req ) {

  char *        text;
  size_t        len;
  bool          force = false, inUse = false, code = false;
  problems_t    problems;
  drv_install_t out;
  upload_mod_t  u = { 0 };
  if ( !protoOptBool( t_req, "force", &force ) ) {

    return ERR_BAD_ARGS;
  }
  err_t err = cmdTakeDocumentMax( t_req, kMaxDriverBytes, &text, &len );
  if ( ERR_OK != err ) {

    return err;
  }
  cmdProblemsInit( &problems );
  err             = roomFor( t_req, text, len, &inUse, &code );
  err             = ERR_OK == err ? installModule( t_req, text, len, code, &u ) : err;
  bool reported   = ERR_OK != err;  // room and module errors are reported already (with their own details)
  err             = ERR_OK == err ? drvRegistryInstallCode( text, len, u.wasm, u.len, force, &out, &problems ) : err;
  bool registered = ERR_OK == err;
  if ( registered ) {

    err = store( t_req, out.id, text, len, &u );
  }
  memFree( text );
  memFree( u.wasm );
  if ( reported ) {

    return err;
  }
  if ( ERR_EXISTS == err ) {

    return protoFail( t_req, err, "This or a newer version is installed; pass \"force\": true to replace it" );
  }
  if ( ERR_UNSUPPORTED == err ) {

    return protoFail( t_req, err, "This firmware has no VM and the package is not compiled in" );
  }
  if ( ERR_OK == err ) {

    cJSON_AddStringToObject( t_req->r, "id", out.id );
    cJSON_AddStringToObject( t_req->r, "version", out.version );
    cJSON_AddBoolToObject( t_req->r, "replaced", out.replaced );
  }
  if ( registered ) {

    announce( t_req, out.id, inUse );  // also when storing failed: the catalog in RAM has changed all the same
  }
  return driverProblems( t_req, &problems, err );
}

static err_t cmdRemove( proto_req_t * t_req ) {

  const char * id;
  if ( !protoArgStr( t_req, "id", &id ) ) {

    return ERR_BAD_ARGS;
  }
  switch ( drvRegistryRemove( id ) ) {

    case ERR_OK: break;
    case ERR_NOT_FOUND: return protoFail( t_req, ERR_NOT_FOUND, "No driver \"%.24s\"", id );
    case ERR_IN_USE: return protoFail( t_req, ERR_IN_USE, "The running graph uses \"%.24s\"", id );
    case ERR_REFUSED: return protoFail( t_req, ERR_REFUSED, "\"%.24s\" is bundled with the firmware; it cannot be removed", id );
    default: return ERR_INTERNAL;
  }
  if ( ERR_OK != storageRemove( kStorageDrvDir, id ) ) {

    logWrite( HAL_LOG_WARN, "Driver %s: the stored file could not be removed", id );
  }
  err_t err = storageRemoveBin( kStorageDrvDir, id, ".wasm" );  // the module goes last (contract §2.11)
  if ( ERR_OK != err && ERR_NOT_FOUND != err ) {

    logWrite( HAL_LOG_WARN, "Driver %s: the stored module could not be removed", id );
  }
  kvstoreRemove( id );
  eventsPost( EVT_CATALOG_CHANGED, NULL, NULL, (int32_t)catalogHash(), 0 );
  return ERR_OK;
}

// A module upload ("wasm") the command did not take, because the manifest or an earlier step failed first, is dropped
// afterwards, so a retry finds its slot free (uploads are never evicted). A taken upload is gone already.
static err_t dropUnused( proto_req_t * t_req, err_t ( *t_cmd )( proto_req_t * ) ) {

  err_t    err = t_cmd( t_req );
  uint32_t x;
  if ( xferHandleValue( cJSON_GetObjectItemCaseSensitive( t_req->args, "wasm" ), &x ) ) {

    xferDrop( x );
  }
  return err;
}

static err_t cmdCheckOnce( proto_req_t * t_req ) { return dropUnused( t_req, cmdCheck ); }
static err_t cmdTestOnce( proto_req_t * t_req ) { return dropUnused( t_req, cmdTest ); }
static err_t cmdInstallOnce( proto_req_t * t_req ) { return dropUnused( t_req, cmdInstall ); }

const proto_cmd_t g_cmdDrv[] = {
  { "drv.list", cmdList, 0 },
  { "drv.read", cmdRead, 0 },
  { "drv.check", cmdCheckOnce, 0 },
  { "drv.test", cmdTestOnce, PROTO_CONTROL },
  { "drv.install", cmdInstallOnce, PROTO_CONTROL },
  { "drv.remove", cmdRemove, PROTO_CONTROL },
};
const size_t g_cmdDrvCount = sizeof g_cmdDrv / sizeof g_cmdDrv[0];
