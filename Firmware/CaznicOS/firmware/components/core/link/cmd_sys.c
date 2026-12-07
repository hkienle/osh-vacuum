// cmd_sys.c – Session and system commands (PLAN §6.3): hello, ping, sys.get, sys.set, sys.reboot, sys.sleep,
// sys.factory_reset, sys.log.
#include <stdio.h>
#include <string.h>

#include "base/log.h"
#include "caznic/limits.h"
#include "driver/drv_model.h"
#include "graph/catalog.h"
#include "link/cmds.h"
#include "link/device.h"
#include "link/setvals.h"
#include "services/kvstore.h"
#include "services/storage.h"
#include "vm/drvvm.h"

enum { kLogBudget = 1800 };

static void addLimits( cJSON * t_r ) {

  cJSON * l = cJSON_AddObjectToObject( t_r, "limits" );
  cJSON_AddNumberToObject( l, "line", kLineMax );
  cJSON_AddNumberToObject( l, "chunk", kXferChunk );
  cJSON_AddNumberToObject( l, "xfer", kXferUploadMax );
  cJSON_AddNumberToObject( l, "nodes", kMaxNodes );
  cJSON_AddNumberToObject( l, "links", kMaxLinks );
  cJSON_AddNumberToObject( l, "driver_nodes", kMaxDriverNodes );
  cJSON_AddNumberToObject( l, "pixels", kMaxLedPixels );
  cJSON_AddNumberToObject( l, "configs", kMaxConfigs );
  cJSON_AddNumberToObject( l, "config_bytes", kMaxConfigBytes );
  cJSON_AddNumberToObject( l, "drivers", kMaxInstalledDrivers );
  cJSON_AddNumberToObject( l, "driver_bytes", kMaxDriverBytes );
  cJSON_AddNumberToObject( l, "overrides", kMaxOverrides );
  cJSON_AddNumberToObject( l, "in_flight", kMaxInFlight );
  cJSON_AddNumberToObject( l, "wasm_bytes", kMaxWasmBytes );
  cJSON_AddNumberToObject( l, "code_packages", kMaxCodePackages );
  cJSON_AddNumberToObject( l, "code_nodes", kMaxCodeNodes );
}

// code: {abi, budgets: {fn: [insns, host_ms]}} beside caps "code" (M23 contract §2.8).
static void addCode( cJSON * t_r ) {

  cJSON * code    = cJSON_AddObjectToObject( t_r, "code" );
  cJSON * budgets = cJSON_CreateObject();
  cJSON_AddNumberToObject( code, "abi", 1 );
  for ( int fn = 0; fn < VM_FN_COUNT; ++fn ) {

    cJSON * pair = cJSON_AddArrayToObject( budgets, vmFnName( (vm_fn_t)fn ) );
    cJSON_AddItemToArray( pair, cJSON_CreateNumber( g_vmBudget[fn].insns ) );
    cJSON_AddItemToArray( pair, cJSON_CreateNumber( g_vmBudget[fn].hostMs ) );
  }
  cJSON_AddItemToObject( code, "budgets", budgets );
}

static err_t cmdHello( proto_req_t * t_req ) {

  bool control = false;
  if ( !protoOptBool( t_req, "control", &control ) ) {

    return ERR_BAD_ARGS;
  }
  const core_platform_t * p = devicePlatform();
  hal_chip_info_t         info;
  char                    hash[9];
  halChipInfo( &info );
  snprintf( hash, sizeof hash, "%08lx", (unsigned long)catalogHash() );
  bool    has = protoHello( t_req->link, control );
  cJSON * r   = t_req->r;
  cJSON_AddNumberToObject( r, "proto", kProtoVersion );
  cJSON_AddStringToObject( r, "fw", p->fwVersion ? p->fwVersion : "0.0.0" );
  cJSON_AddStringToObject( r, "build", p->build ? p->build : "" );
  cJSON_AddStringToObject( r, "board", p->board ? p->board : "main-pcb-v2" );
  cJSON_AddStringToObject( r, "name", deviceSettings()->name );
  cJSON_AddStringToObject( r, "mac", info.mac );
  cJSON * caps = cJSON_AddArrayToObject( r, "caps" );
  cJSON_AddItemToArray( caps, cJSON_CreateString( "ble" ) );
  if ( p->sim ) {

    cJSON_AddItemToArray( caps, cJSON_CreateString( "sim" ) );
  }
  cJSON_AddItemToArray( caps, cJSON_CreateString( "values" ) );  // values.* and hw.* (set values, hardware profile)
  if ( vmAvailable() ) {

    cJSON_AddItemToArray( caps, cJSON_CreateString( "code" ) );  // custom blocks run in the VM (M23)
    addCode( r );
  }
  cJSON_AddItemToArray( cJSON_AddArrayToObject( r, "cfg_formats" ), cJSON_CreateNumber( 1 ) );
  cJSON_AddNumberToObject( r, "drv_caps", kDrvCaps );
  cJSON_AddStringToObject( r, "catalog_hash", hash );
  addLimits( r );
  cJSON_AddBoolToObject( r, "safe_mode", deviceSafeMode() );
  if ( deviceBootNote()[0] ) {

    cJSON_AddStringToObject( r, "boot_note", deviceBootNote() );
  }
  else {

    cJSON_AddNullToObject( r, "boot_note" );
  }
  cJSON_AddBoolToObject( r, "control", has );
  return ERR_OK;
}

static err_t cmdPing( proto_req_t * t_req ) {

  cJSON_AddNumberToObject( t_req->r, "ms", halNowMs() );
  return ERR_OK;
}

static err_t cmdSysGet( proto_req_t * t_req ) {

  hal_chip_info_t info;
  size_t          total = 0, used = 0;
  halChipInfo( &info );
  protoSetResult( t_req, storageSettingsJson( deviceSettings() ) );
  cJSON * chip = cJSON_AddObjectToObject( t_req->r, "chip" );
  cJSON_AddStringToObject( chip, "model", info.model );
  cJSON_AddStringToObject( chip, "mac", info.mac );
  cJSON_AddNumberToObject( chip, "cpu_mhz", info.cpuMhz );
  cJSON_AddNumberToObject( t_req->r, "flash_mb", info.flashBytes / ( 1024.0 * 1024.0 ) );
  cJSON_AddNumberToObject( t_req->r, "psram_mb", info.psramBytes / ( 1024.0 * 1024.0 ) );
  cJSON_AddStringToObject( t_req->r, "reset_reason", info.resetReason );
  cJSON_AddStringToObject( t_req->r, "fw", devicePlatform()->fwVersion ? devicePlatform()->fwVersion : "" );
  if ( ERR_OK == storageUsage( &total, &used ) ) {

    cJSON * st = cJSON_AddObjectToObject( t_req->r, "storage" );
    cJSON_AddNumberToObject( st, "total", (double)total );
    cJSON_AddNumberToObject( st, "used", (double)used );
  }
  return ERR_OK;
}

static err_t cmdSysSet( proto_req_t * t_req ) {

  cJSON * patch = cJSON_Duplicate( t_req->args, true );  // the settings fields sit beside req and cmd
  cJSON_DeleteItemFromObjectCaseSensitive( patch, "req" );
  cJSON_DeleteItemFromObjectCaseSensitive( patch, "cmd" );
  err_t err = deviceUpdateSettings( patch, t_req->msg, sizeof t_req->msg );
  cJSON_Delete( patch );
  if ( ERR_OK == err ) {

    protoSetResult( t_req, storageSettingsJson( deviceSettings() ) );
  }
  return err;
}

static err_t cmdSysReboot( proto_req_t * t_req ) {

  static const char * const kModes[] = { "normal", "bootloader", "safe" };
  const char *              mode     = "normal";
  if ( !protoOptStr( t_req, "mode", &mode ) ) {

    return ERR_BAD_ARGS;
  }
  for ( int k = 0; k < 3; ++k ) {

    if ( 0 == strcmp( mode, kModes[k] ) ) {

      logWrite( HAL_LOG_INFO, "Reboot (%s) requested", mode );
      deviceRequestReset( (hal_reset_t)k );
      return ERR_OK;
    }
  }
  return protoFail( t_req, ERR_BAD_ARGS, "\"mode\" must be \"normal\", \"bootloader\" or \"safe\"" );
}

static err_t cmdSysSleep( proto_req_t * t_req ) {

  (void)t_req;
  deviceRequestSleep();
  return ERR_OK;
}

static err_t cmdFactoryReset( proto_req_t * t_req ) {

  const char * confirm = "";
  if ( !protoOptStr( t_req, "confirm", &confirm ) || 0 != strcmp( confirm, "erase" ) ) {

    return protoFail( t_req, ERR_BAD_ARGS, "Pass \"confirm\": \"erase\" to erase all stored configurations, drivers and settings" );
  }
  kvstoreFreeze();  // a running code package must not write its store back into the erased storage
  setvalsFreeze();  // nor the reboot's flush the kept values and pending set values
  if ( ERR_OK != storageFormat() ) {

    return protoFail( t_req, ERR_STORAGE, "The storage could not be erased" );
  }
  logWrite( HAL_LOG_WARN, "Factory reset" );
  deviceRequestReset( HAL_RESET_NORMAL );
  return ERR_OK;
}

static cJSON * logEntry( size_t t_index ) {

  char     text[kLogLineMax];
  uint32_t ms  = 0;
  int      lvl = logLine( t_index, text, sizeof text, &ms );
  cJSON *  one = cJSON_CreateObject();
  cJSON_AddNumberToObject( one, "ms", ms );
  cJSON_AddStringToObject( one, "lvl", lvl >= 0 ? logLevelName( (hal_log_level_t)lvl ) : "info" );
  cJSON_AddStringToObject( one, "msg", text );
  return one;
}

// The newest n lines that fit one protocol line, oldest first.
static err_t cmdSysLog( proto_req_t * t_req ) {

  double n = 20;
  if ( !protoOptNum( t_req, "n", 1, kLogLines, &n ) ) {

    return ERR_BAD_ARGS;
  }
  size_t  count  = logCount() < (size_t)n ? logCount() : (size_t)n;
  size_t  used   = 0;
  cJSON * newest = cJSON_CreateArray();
  size_t  k      = 0;
  while ( k < count && protoBudgetAdd( newest, logEntry( k ), kLogBudget, &used ) ) {

    k++;
  }
  cJSON * lines = cJSON_AddArrayToObject( t_req->r, "lines" );
  for ( int i = cJSON_GetArraySize( newest ) - 1; i >= 0; --i ) {

    cJSON_AddItemToArray( lines, cJSON_DetachItemFromArray( newest, i ) );
  }
  cJSON_Delete( newest );
  if ( k < count ) {

    cJSON_AddTrueToObject( t_req->r, "truncated" );
  }
  return ERR_OK;
}

const proto_cmd_t g_cmdSys[] = {
  { "hello", cmdHello, 0 },
  { "ping", cmdPing, 0 },
  { "sys.get", cmdSysGet, 0 },
  { "sys.set", cmdSysSet, PROTO_CONTROL },
  { "sys.reboot", cmdSysReboot, PROTO_CONTROL },
  { "sys.sleep", cmdSysSleep, PROTO_CONTROL },
  { "sys.factory_reset", cmdFactoryReset, PROTO_CONTROL },
  { "sys.log", cmdSysLog, 0 },
};
const size_t g_cmdSysCount = sizeof g_cmdSys / sizeof g_cmdSys[0];
