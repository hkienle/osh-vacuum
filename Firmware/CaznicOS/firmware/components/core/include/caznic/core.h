// core.h – What a platform (ESP32 tasks, the simulator loop, caznic-tool) calls to run the CaznicOS core.
// The core is a set of step functions; see docs/PROTOCOL.md "Porting" for periods, order and the HAL to implement.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/err.h"
#include "hal/hal.h"

// A file compiled into the firmware image (EMBED_TXTFILES on the device, generated C arrays on the host).
typedef struct {
  const char * name;  // file name, e.g. "sht40.json"
  const char * text;  // contents (not necessarily terminated)
  size_t       len;
} core_file_t;

// Everything the core needs from the platform besides hal.h.
typedef struct {
  const core_file_t * drivers;         // bundled driver files
  size_t              driverCount;
  const core_file_t * defaultConfig;   // configs/default.json (the factory configuration)
  const char *        fwVersion;       // semver of the firmware, e.g. "0.1.0"
  const char *        build;           // build id (date or commit)
  const char *        board;           // "main-pcb-v2"
  bool                sim;             // true in simulator builds: `hello.caps` contains "sim", sim.* commands exist
  bool                vmTask;          // a drvvm task calls drvvmStep (the device); else code jobs run inline (M23)
} core_platform_t;

// Boot sequence PLAN §3.7 steps 4–9 (the platform did step 1–3: halInit, safety task). Returns ERR_OK; boot problems
// never fail the boot, they end up in the boot note (`hello.boot_note`).
err_t coreInit( const core_platform_t * t_platform );

// Frees everything coreInit allocated (host tests and the simulator; the device never calls it).
void coreShutdown( void );

// ---------------------------------------------------------------- step functions (PLAN §3.4)
// Period and order on the device: safetyStep 10 ms (highest priority), controlStep 10 ms, senseStep 10 ms, ioStep 5 ms,
// linkStep 5 ms.
void safetyStep( void );   // fault flag bookkeeping, supervised limits, stop latch, control watchdog
void controlStep( void );  // buttons, graph tick (runtimeTick), motor, brush, status LED
void senseStep( void );    // current sense (INA237): its own task, so a slow module init on the bus never starves it
void ioStep( void );       // NTC, chip temperature, driver I/O, display flush, LED strip refresh
void linkStep( void );     // RX lines → commands, telemetry and events, storage writes, housekeeping
void drvvmStep( void );    // code blocks (M23): runs the queued VM jobs; the drvvm task, 10 ms, only with vmTask

// Called by a 100 ms timer independent of the tasks: cuts the power outputs if controlStep stalled for 300 ms.
void safetyWatchdog( void );

// Pushes received bytes of a transport into the core (any task; copies the bytes).
void linkRxBytes( hal_link_t t_link, const uint8_t * t_buf, size_t t_n );
