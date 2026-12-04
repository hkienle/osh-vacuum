// core.c – The platform entry points of caznic/core.h: boot (PLAN §3.7) and the control and io step functions
// (PLAN §3.4). Each step only calls service and graph step functions in a fixed order.
#include "caznic/core.h"

#include <stdio.h>
#include <string.h>

#include "base/events.h"
#include "base/json.h"
#include "base/log.h"
#include "base/mem.h"
#include "caznic/limits.h"
#include "driver/drv_code.h"
#include "driver/drv_registry.h"
#include "driver/drv_work.h"
#include "graph/catalog.h"
#include "graph/iosched.h"
#include "graph/layers.h"
#include "graph/menu.h"
#include "graph/runtime.h"
#include "link/configs.h"
#include "link/setvals.h"
#include "link/device.h"
#include "link/frame.h"
#include "link/proto.h"
#include "link/telemetry.h"
#include "link/xfer.h"
#include "nodes/nodes.h"
#include "services/battery.h"
#include "services/brush.h"
#include "services/buttons.h"
#include "services/i2cbus.h"
#include "services/kvstore.h"
#include "services/spibus.h"
#include "services/uartport.h"
#include "services/leds.h"
#include "services/motor.h"
#include "services/ntc.h"
#include "services/rails.h"
#include "services/safety.h"
#include "services/statled.h"
#include "services/storage.h"
#include "vm/drvvm.h"

enum { kBootProblems = 8, kOrphansMax = 8 };

static uint32_t m_busRailGen;  // 3V3_EXT generation the I2C devices were set up for

// Boot-loop guard (PLAN §3.7 step 4): the counter survives resets and is cleared after 20 s of uptime (deviceStep).
static bool bootGuard( void ) {

  uint32_t n = halBootCounterGet() + 1;
  halBootCounterSet( n );
  bool held = halButtonRaw( BTN_PLUS ) && halButtonRaw( BTN_MINUS );
  if ( n >= kBootCounterSafe || held ) {

    char note[kBootNoteMax];
    snprintf( note, sizeof note, "Safe mode (%s): no stored configuration or installed driver was loaded",
              held ? "PLUS and MINUS held at power-on" : "the device restarted repeatedly" );
    deviceSetBootNote( note );
    logWrite( HAL_LOG_WARN, "%s", note );
    return true;
  }
  return false;
}

// Services in dependency order; 3V3_EXT stays on while the device is awake (the over-current alert needs it).
static void initServices( void ) {

  railsInit();
  safetyInit();
  i2cbusInit();
  spibusInit();
  uartportInit();
  batteryInit();
  ntcInit();
  buttonsInit();
  ledsInit();
  statledInit();
  motorInit();
  brushInit();
  railsHold( RAIL_3V3_EXT );
  halDelayMs( kRailSettleMs );
  m_busRailGen = railsGeneration( RAIL_3V3_EXT );
}

static void logProblems( const char * t_what, const problems_t * t_problems ) {

  for ( uint16_t k = 0; k < t_problems->count; ++k ) {

    logWrite( HAL_LOG_ERROR, "%s: %s %s", t_what, t_problems->items[k].path, t_problems->items[k].msg );
  }
}

// One stored driver of /drv; it wins over the bundled version (it was installed on purpose, maybe with force).
static void installStored( void * t_ctx, const char * t_id, size_t t_size ) {

  char *        text = NULL;
  size_t        len  = 0;
  problem_t     items[kBootProblems];
  problems_t    problems;
  drv_install_t out;
  (void)t_ctx;
  (void)t_size;
  problemsInit( &problems, items, kBootProblems );
  err_t err = storageRead( kStorageDrvDir, t_id, kMaxDriverBytes, &text, &len );
  err       = ERR_OK == err ? drvRegistryInstall( text, len, true, &out, &problems ) : err;
  memFree( text );
  if ( ERR_OK != err ) {

    logWrite( HAL_LOG_ERROR, "Installed driver %s not loaded: %s", t_id, errName( err ) );
    logProblems( t_id, &problems );
  }
}

typedef struct {
  char ids[kOrphansMax][kDrvIdMax + 1];
  int  count;
} orphans_t;

static void noteModule( void * t_ctx, const char * t_name, size_t t_size ) {

  orphans_t * o = t_ctx;
  size_t      n = strlen( t_name );
  (void)t_size;
  if ( o->count < kOrphansMax && n > 5 && n - 5 <= kDrvIdMax && 0 == strcmp( t_name + n - 5, ".wasm" ) ) {

    memcpy( o->ids[o->count], t_name, n - 5 );
    o->ids[o->count++][n - 5] = 0;
  }
}

// A module without its manifest (drv.install writes the module first, drv.remove deletes it last) is deleted at boot
// (M23 contract §2.11). The names are collected first: no file is removed while the directory is being listed.
static void dropOrphanModules( void ) {

  orphans_t o = { .count = 0 };
  size_t    n = 0;
  halFsList( kStorageDrvDir, noteModule, &o );
  for ( int k = 0; k < o.count; ++k ) {

    if ( ERR_NOT_FOUND == storageSizeBin( kStorageDrvDir, o.ids[k], ".json", &n ) ) {

      logWrite( HAL_LOG_WARN, "Boot: module %s.wasm without its manifest deleted", o.ids[k] );
      storageRemoveBin( kStorageDrvDir, o.ids[k], ".wasm" );
    }
  }
}

// Native node types, bundled drivers and code packages, then the installed ones (not in safe mode). A driver that
// fails to load is skipped and logged (PLAN §3.7 step 7).
static void initCatalog( bool t_safeMode ) {

  problem_t  items[kBootProblems];
  problems_t problems;
  const core_platform_t * p = devicePlatform();
  problemsInit( &problems, items, kBootProblems );
  catalogInit();
  nodesRegister( &problems );
  drvRegistryInit();
  drvRegistryLoadBundled( p->drivers, p->driverCount, &problems );
  drvRegistryLoadNative( &problems );
  logProblems( "Boot", &problems );
  dropOrphanModules();
  if ( !t_safeMode ) {

    storageList( kStorageDrvDir, installStored, NULL );
  }
}

// Code blocks (M23): the VM, the work queue, the pool of instances and the stores of the packages. Jobs run inline
// during the boot (installed packages are checked before any task runs); coreInit switches to the drvvm task's queue
// at its end.
static void initCode( void ) {

  vmInit();
  drvWorkInit( false, false );
  drvCodeInit();
  kvstoreInit();
}

// The link layer: frames, transfers, sessions, telemetry, stored configurations.
static void initLink( void ) {

  if ( !frameInit() ) {

    logWrite( HAL_LOG_ERROR, "Boot: no memory for the link buffers" );
  }
  xferInit();
  protoInit();
  telemetryInit();
  configsInit();
  setvalsInit();
}

err_t coreInit( const core_platform_t * t_platform ) {

  deviceInit( t_platform );
  jsonInit();
  eventsInit();
  logInit();
  bool safe = bootGuard();
  deviceSetSafeMode( safe );
  initServices();
  deviceLoadSettings();
  initCode();
  initCatalog( safe );
  initLink();
  runtimeInit();
  ioschedReset();
  configsBoot( safe );
  if ( safe ) {

    statledSetMode( STATLED_SAFE );
  }
  hal_button_t btn;
  if ( HAL_WAKE_BUTTON == halWakeCause( &btn ) ) {

    buttonsWake( btn );  // the press that woke the device counts (PLAN §3.7 step 10)
  }
  safetyBootDone();
  drvWorkInit( t_platform->vmTask, t_platform->vmTask );  // from now on the drvvm task runs the jobs (device)
  menuSetFirmware( t_platform->fwVersion );
  logWrite( HAL_LOG_INFO, "CaznicOS %s started%s", t_platform->fwVersion ? t_platform->fwVersion : "", safe ? " in safe mode" : "" );
  return ERR_OK;
}

void coreShutdown( void ) {

  telemetryShutdown();
  xferShutdown();
  frameShutdown();
  runtimeShutdown();
  layersShutdown();
  drvWorkInit( false, false );  // queued jobs are dropped: drvCodeReset frees what they would have freed
  drvCodeReset();               // after the graphs: their nodes no longer hold pool entries
  kvstoreFlush();
  kvstoreInit();
  vmShutdown();
  catalogShutdown();
  drvRegistryInit();
  motorInit();
  brushInit();
  railsInit();
}

// ---------------------------------------------------------------- step functions

void controlStep( void ) {

  safetyControlAlive();
  buttonsStep();
  runtimeTick();
  motorStep();
  brushStep();
  statledStep();
}

// After 3V3_EXT was off (load-switch fault, reset) the bus and every device on it start over.
static void checkBusPower( void ) {

  uint32_t gen = railsGeneration( RAIL_3V3_EXT );
  if ( gen == m_busRailGen || railsOnForMs( RAIL_3V3_EXT ) < kRailSettleMs ) {

    return;
  }
  m_busRailGen = gen;
  i2cbusRecover();
  ioschedRestartAll();
}

void senseStep( void ) { batteryStep(); }

void drvvmStep( void ) { drvWorkStep(); }

void ioStep( void ) {

  checkBusPower();
  ntcStep();
  ioschedStep();
  ledsStep();
}

void linkStep( void ) {

  protoStep();
  setvalsStep();
  configsStep();
  telemetryStep();
  xferStep();
  kvstoreStep( halNowUs() );
  runtimeCollect();
  frameFlush();
  deviceStep( frameIdle() );
}
