// device.h – Device-wide state shared by the boot sequence and the commands: the platform description, safe mode and
// the boot note, the settings and their effect on the services, deferred reboot and sleep, and power housekeeping.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "base/err.h"
#include "caznic/core.h"
#include "services/storage.h"

enum {
  kBootNoteMax        = 200,
  kBootCounterSafe    = 3,      // boots without 20 s of uptime in between that enter safe mode (PLAN §3.7 step 4)
  kBootCounterClearMs = 20000,  // uptime after which the boot counts as good
};

// Stores the platform description and resets the state (called first by coreInit).
void deviceInit( const core_platform_t * t_platform );

const core_platform_t * devicePlatform( void );

// Safe mode: no stored configuration runs (PLAN §3.7 step 4).
bool deviceSafeMode( void );
void deviceSetSafeMode( bool t_on );

// Why the device does not run what it would normally run ("" when everything started as stored).
const char * deviceBootNote( void );
void         deviceSetBootNote( const char * t_note );

// Settings: loaded from storage at boot, applied to the services (protection limits).
void               deviceLoadSettings( void );
const settings_t * deviceSettings( void );

// sys.set: checks and applies a partial settings object, then stores it. ERR_BAD_ARGS (t_msg names the field) or
// ERR_STORAGE (applied but not stored).
err_t deviceUpdateSettings( const cJSON * t_patch, char * t_msg, size_t t_size );

// Reboot or deep sleep once the pending responses have left (sys.reboot, sys.sleep, sys.factory_reset).
void deviceRequestReset( hal_reset_t t_mode );
void deviceRequestSleep( void );

// Something kept the device busy (a link request); restarts the sleep timer.
void deviceNoteActivity( void );

// Link task housekeeping: clears the boot counter after 20 s, runs a requested reboot or sleep when t_txIdle, and
// puts the device to sleep after `power.sleep_after_min` without motor, button or link activity.
void deviceStep( bool t_txIdle );
