// cmd_drv.c – Drivers (PLAN §6.3 "I2C and drivers", §5.6–5.7): drv.list, drv.read, drv.check, drv.test,
// drv.install (stored in /drv, emits catalog.changed), drv.remove.
#include <stdio.h>
#include <string.h>

#include "base/events.h"
#include "base/json.h"
#include "base/log.h"
#include "base/mem.h"
#include "caznic/limits.h"
#include "driver/drv_load.h"
#include "driver/drv_registry.h"
#include "driver/drv_test.h"
#include "driver/drv_vectors.h"
#include "graph/catalog.h"
#include "link/cmds.h"
#include "link/configs.h"
#include "link/xfer.h"
#include "services/i2cbus.h"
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

// ---------------------------------------------------------------- drv.list, drv.read

static cJSON * listItem( const drv_record_t * t_r ) {

  cJSON * item = cJSON_CreateObject();
  cJSON_AddStringToObject( item, "id", t_r->id );
  cJSON_AddStringToObject( item, "version", t_r->version );
  cJSON_AddStringToObject( item, "name", t_r->name );
  cJSON_AddStringToObject( item, "category", t_r->kind );
  cJSON_AddStringToObject( item, "source", DRV_SRC_INSTALLED == t_r->source ? "installed" : "bundled" );
  cJSON_AddBoolToObject( item, "in_use", drvRegistryInUse( t_r->id ) );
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

static err_t cmdRead( proto_req_t * t_req ) {

  const char * id;
  char *       text = NULL;
  size_t       len  = 0;
  if ( !protoArgStr( t_req, "id", &id ) ) {

    return ERR_BAD_ARGS;
  }
  const drv_record_t * r = drvRegistryFind( id );
  if ( !r ) {

    return protoFail( t_req, ERR_NOT_FOUND, "No driver \"%.24s\"", id );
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

static void addVectors( proto_req_t * t_req, const drv_model_t * t_m, cJSON * t_tests, size_t * t_used, bool * t_ok ) {

  static drv_vector_result_t res[kVectorsMax];  // link task only
  int                        count  = 0;
  int                        failed = drvVectorsRun( t_m, res, kVectorsMax, &count );
  *t_ok                             = *t_ok && 0 == failed;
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

static err_t cmdCheck( proto_req_t * t_req ) {

  char *        text;
  size_t        len, used = 0;
  problems_t    problems;
  drv_model_t * m   = NULL;
  err_t         err = cmdTakeDocument( t_req, &text, &len );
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
  cJSON * all   = jsonFromProblems( &problems );
  cJSON * list  = cJSON_CreateArray();
  cJSON * tests = cJSON_CreateArray();
  while ( all && all->child && protoBudgetAdd( list, cJSON_DetachItemViaPointer( all, all->child ), kCheckBudget, &used ) ) {}
  if ( all && all->child ) {

    cJSON_AddTrueToObject( t_req->r, "truncated" );
  }
  cJSON_Delete( all );
  if ( m ) {

    addVectors( t_req, m, tests, &used, &ok );
    drvModelFree( m );
  }
  cJSON_AddBoolToObject( t_req->r, "ok", ok );
  cJSON_AddItemToObject( t_req->r, "problems", list );
  cJSON_AddItemToObject( t_req->r, "tests", tests );
  return ERR_OK;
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

// Where the device sits: addr and mux_ch on I2C, cs on SPI (the driver's default when absent), nothing on UART.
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

// Keeps the trace within one protocol line together with the rest of the result.
static void trimTrace( proto_req_t * t_req ) {

  cJSON * all  = cJSON_DetachItemFromObjectCaseSensitive( t_req->r, "trace" );
  char *  rest = jsonPrint( t_req->r );
  size_t  used = rest ? strlen( rest ) + 16 : kTestBudget;
  memFree( rest );
  cJSON * trace = cJSON_AddArrayToObject( t_req->r, "trace" );
  while ( all && all->child && protoBudgetAdd( trace, cJSON_DetachItemViaPointer( all, all->child ), kTestBudget, &used ) ) {}
  if ( all && all->child ) {

    cJSON_AddTrueToObject( t_req->r, "truncated" );
  }
  cJSON_Delete( all );
}

// The model to test: an uploaded file (x, loaded into RAM only) or an installed driver (id). *t_own is set when the
// caller must free the model.
static err_t testModel( proto_req_t * t_req, const drv_model_t ** t_m, drv_model_t ** t_own ) {

  const char * id = NULL;
  char *       text;
  size_t       len;
  problems_t   problems;
  *t_own = NULL;
  if ( !protoOptStr( t_req, "id", &id ) ) {

    return ERR_BAD_ARGS;
  }
  if ( id ) {

    *t_m = drvRegistryModel( id );
    return *t_m ? ERR_OK : protoFail( t_req, ERR_NOT_FOUND, "No driver \"%.24s\"", id );
  }
  err_t err = cmdTakeDocument( t_req, &text, &len );
  if ( ERR_OK != err ) {

    return err;
  }
  cmdProblemsInit( &problems );
  err = drvLoad( text, len, true, t_own, &problems );  // an actuator's tests run before it may move anything
  memFree( text );
  *t_m = *t_own;
  return driverProblems( t_req, &problems, err );
}

// An actuator moves on the device only while safety lets it, and an uploaded one only once its test vectors pass
// (proposal §2.5: the safe bytes are proven before they are needed).
static err_t actuatorMayRun( proto_req_t * t_req, const drv_model_t * t_m ) {

  drv_vector_result_t res;
  if ( !t_m->actuator ) {

    return ERR_OK;
  }
  if ( safetyActuatorsHeld() ) {

    return protoFail( t_req, ERR_REFUSED, "Actuators are held (%s): arm the outputs or reset STOP first",
                      safetyStateName() );
  }
  if ( t_m->tests && drvVectorsFirstFailure( t_m, &res ) >= 0 ) {

    return protoFail( t_req, ERR_INVALID_DRIVER, "Test \"%.40s\" fails: %.80s. An actuator runs on the device only when its tests pass", res.name, res.msg );
  }
  return ERR_OK;
}

static err_t cmdTest( proto_req_t * t_req ) {

  drv_test_args_t     args;
  const drv_model_t * m;
  drv_model_t *       own;
  err_t               err = testModel( t_req, &m, &own );
  if ( ERR_OK == err && !testArgs( t_req, m, &args ) ) {

    err = ERR_BAD_ARGS;
  }
  if ( ERR_OK == err ) {

    err = actuatorMayRun( t_req, m );
  }
  if ( ERR_OK == err ) {

    err = DRV_BUS_I2C == m->bus ? checkAddrs( t_req, m, args.addr, args.muxCh ) : cmdJ40Free( t_req, m, args.cs );
  }
  if ( ERR_OK == err ) {

    err = drvTestRun( m, &args, t_req->r, t_req->msg, sizeof t_req->msg );
    trimTrace( t_req );
  }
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
// version that is about to be replaced (asked before, since the catalog lists the new entry afterwards).
static err_t roomFor( proto_req_t * t_req, const char * t_text, size_t t_len, bool * t_inUse ) {

  cJSON *              doc = jsonParse( t_text, t_len );
  const char *         id  = jsonStr( doc, "id", "" );
  const drv_record_t * r   = drvRegistryFind( id );
  bool                 ok  = ( r && DRV_SRC_INSTALLED == r->source ) || installedCount() < kMaxInstalledDrivers;
  *t_inUse                 = r && drvRegistryInUse( id );
  cJSON_Delete( doc );
  return ok ? ERR_OK : protoFail( t_req, ERR_STORAGE, "Up to %d drivers can be installed; remove one first", kMaxInstalledDrivers );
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

static err_t cmdInstall( proto_req_t * t_req ) {

  char *        text;
  size_t        len;
  bool          force = false;
  problems_t    problems;
  drv_install_t out;
  bool          inUse = false;
  if ( !protoOptBool( t_req, "force", &force ) ) {

    return ERR_BAD_ARGS;
  }
  err_t err = cmdTakeDocument( t_req, &text, &len );
  if ( ERR_OK != err ) {

    return err;
  }
  cmdProblemsInit( &problems );
  err = roomFor( t_req, text, len, &inUse );
  err             = ERR_OK == err ? drvRegistryInstall( text, len, force, &out, &problems ) : err;
  bool registered = ERR_OK == err;
  if ( registered && ERR_OK != storageWrite( kStorageDrvDir, out.id, text, len ) ) {

    err = protoFail( t_req, ERR_STORAGE, "\"%s\" runs, but could not be stored and is gone after a reboot", out.id );
  }
  memFree( text );
  if ( ERR_EXISTS == err ) {

    return protoFail( t_req, err, "This or a newer version is installed; pass \"force\": true to replace it" );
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
  eventsPost( EVT_CATALOG_CHANGED, NULL, NULL, (int32_t)catalogHash(), 0 );
  return ERR_OK;
}

const proto_cmd_t g_cmdDrv[] = {
  { "drv.list", cmdList, 0 },
  { "drv.read", cmdRead, 0 },
  { "drv.check", cmdCheck, 0 },
  { "drv.test", cmdTest, PROTO_CONTROL },
  { "drv.install", cmdInstall, PROTO_CONTROL },
  { "drv.remove", cmdRemove, PROTO_CONTROL },
};
const size_t g_cmdDrvCount = sizeof g_cmdDrv / sizeof g_cmdDrv[0];
