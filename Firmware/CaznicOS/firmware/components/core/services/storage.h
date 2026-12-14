// storage.h – Files of the device (PLAN §3.6): stored configurations /cfg/<id>.json, the active id /cfg/active,
// installed drivers /drv/<id>.json with the modules of code packages /drv/<id>.wasm, the stores of code packages
// /kv/<id>.json and the device settings /sys/settings.json. Every write is atomic (halFsWrite).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/err.h"
#include "cJSON.h"

#define kStorageCfgDir "/cfg"
#define kStorageDrvDir "/drv"
#define kStorageKvDir  "/kv"

typedef enum { BLE_MODE_ALWAYS = 0, BLE_MODE_BUTTON, BLE_MODE_OFF, BLE_MODE_COUNT } ble_mode_t;

enum { kSettingsNameMax = 24 };

// Device settings (sys.get / sys.set, PLAN §6.3).
typedef struct {
  char     name[kSettingsNameMax + 1];  // Bluetooth name and the name the app shows
  float    currentA;                    // protect.current_a, 1–24 A
  float    peakA;                       // protect.peak_a, 1–35 A, not below current_a
  uint16_t peakMs;                      // protect.peak_ms, 0–2000 ms
  uint8_t  cells;                       // protect.cells, 0 = auto, else 3–7
  float    cellMinV;                    // protect.cell_min_v, 2.5–3.7 V
  float    ntcMaxC;                     // protect.ntc_max_c, 40–120 °C
  uint16_t sleepAfterMin;               // power.sleep_after_min, 0 = never, ≤ 240
  uint8_t  bleMode;                     // ble_mode_t
} settings_t;

// Factory settings; the name is "Caznic-XXXX" from the last two bytes of the MAC address.
void storageSettingsDefaults( settings_t * t_out );

// Reads /sys/settings.json over the defaults. A missing or damaged file gives the defaults (ERR_NOT_FOUND / ERR_OK).
err_t storageSettingsLoad( settings_t * t_out );

err_t storageSettingsSave( const settings_t * t_s );

// Settings as the JSON object of sys.get: {name, protect:{…}, power:{…}, ble:{mode}}.
cJSON * storageSettingsJson( const settings_t * t_s );

// Applies a partial settings object (sys.set). Every field is checked before anything changes; ERR_BAD_ARGS with a
// message naming the field otherwise.
err_t storageSettingsPatch( settings_t * t_s, const cJSON * t_patch, char * t_msg, size_t t_size );

// "always" | "button" | "off".
const char * storageBleModeName( uint8_t t_mode );

// ---------------------------------------------------------------- documents in /cfg and /drv

// Reads <t_dir>/<t_id>.json into a new memAlloc block (terminated; free with memFree). ERR_NOT_FOUND, ERR_TOO_LARGE
// (more than t_max bytes), ERR_NO_MEMORY, ERR_STORAGE.
err_t storageRead( const char * t_dir, const char * t_id, size_t t_max, char ** t_text, size_t * t_len );

err_t storageWrite( const char * t_dir, const char * t_id, const char * t_text, size_t t_len );

err_t storageRemove( const char * t_dir, const char * t_id );

// Calls t_fn for every <id>.json in t_dir with the id (without extension) and the file size.
err_t storageList( const char * t_dir, void ( *t_fn )( void * t_ctx, const char * t_id, size_t t_size ), void * t_ctx );

// ---------------------------------------------------------------- binary files <t_dir>/<t_id><t_ext> (code modules)

// Reads the whole file into a new memAlloc(MEM_BIG) block (free with memFree). ERR_NOT_FOUND, ERR_TOO_LARGE (more
// than t_max bytes), ERR_NO_MEMORY, ERR_STORAGE, ERR_BAD_ARGS.
err_t storageReadBin( const char * t_dir, const char * t_id, const char * t_ext, size_t t_max, uint8_t ** t_buf,
                      size_t * t_len );
err_t storageWriteBin( const char * t_dir, const char * t_id, const char * t_ext, const uint8_t * t_buf, size_t t_len );
err_t storageRemoveBin( const char * t_dir, const char * t_id, const char * t_ext );

// Size of the file; ERR_NOT_FOUND when there is none.
err_t storageSizeBin( const char * t_dir, const char * t_id, const char * t_ext, size_t * t_size );

// Id of the active configuration from /cfg/active. ERR_NOT_FOUND when none was stored.
err_t storageActiveGet( char * t_id, size_t t_size );
err_t storageActiveSet( const char * t_id );

// Bytes of the storage partition and bytes used.
err_t storageUsage( size_t * t_total, size_t * t_used );

// Erases every stored file (sys.factory_reset).
err_t storageFormat( void );
