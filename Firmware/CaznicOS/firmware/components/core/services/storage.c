// storage.c – Configurations, installed drivers and settings on the device file system (LittleFS on the board, a
// directory on the host). Ids double as file names, so callers pass only validated ids ([a-z0-9-_]).
#include "services/storage.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "base/json.h"
#include "base/mem.h"
#include "hal/hal.h"
#include "services/safety.h"

enum { kPathMax = 64, kSettingsMax = 2048 };

static const char kSettingsPath[] = "/sys/settings.json";
static const char kActivePath[]   = "/cfg/active";
static const char * const kBleModes[BLE_MODE_COUNT] = { "always", "button", "off" };

const char * storageBleModeName( uint8_t t_mode ) { return t_mode < BLE_MODE_COUNT ? kBleModes[t_mode] : "always"; }

void storageSettingsDefaults( settings_t * t_out ) {

  hal_chip_info_t info;
  halChipInfo( &info );
  memset( t_out, 0, sizeof *t_out );
  size_t n = strlen( info.mac );  // "AA:BB:CC:DD:EE:FF" → "Caznic-EEFF"
  snprintf( t_out->name, sizeof t_out->name, "Caznic-%.2s%.2s", n >= 17 ? info.mac + 12 : "00", n >= 17 ? info.mac + 15 : "00" );
  t_out->currentA      = 20.0f;
  t_out->peakA         = 30.0f;
  t_out->peakMs        = 500;
  t_out->cells         = 0;
  t_out->cellMinV      = 3.0f;
  t_out->ntcMaxC       = 80.0f;
  t_out->sleepAfterMin = 10;
  t_out->bleMode       = BLE_MODE_ALWAYS;
}

cJSON * storageSettingsJson( const settings_t * t_s ) {

  cJSON * root    = cJSON_CreateObject();
  cJSON * protect = cJSON_AddObjectToObject( root, "protect" );
  cJSON_AddStringToObject( root, "name", t_s->name );
  jsonAddFloat( protect, "current_a", t_s->currentA );
  jsonAddFloat( protect, "peak_a", t_s->peakA );
  cJSON_AddNumberToObject( protect, "peak_ms", t_s->peakMs );
  if ( t_s->cells ) {

    cJSON_AddNumberToObject( protect, "cells", t_s->cells );
  }
  else {

    cJSON_AddStringToObject( protect, "cells", "auto" );
  }
  jsonAddFloat( protect, "cell_min_v", t_s->cellMinV );
  jsonAddFloat( protect, "ntc_max_c", t_s->ntcMaxC );
  cJSON_AddNumberToObject( cJSON_AddObjectToObject( root, "power" ), "sleep_after_min", t_s->sleepAfterMin );
  cJSON_AddStringToObject( cJSON_AddObjectToObject( root, "ble" ), "mode", storageBleModeName( t_s->bleMode ) );
  return root;
}

// ---------------------------------------------------------------- settings patch

static bool patchNum( const cJSON * t_obj, const char * t_key, float t_min, float t_max, float * t_out, char * t_msg,
                      size_t t_size, const char * t_path ) {

  const cJSON * it = cJSON_GetObjectItemCaseSensitive( t_obj, t_key );
  if ( !it ) {

    return true;
  }
  if ( !cJSON_IsNumber( it ) || !isfinite( it->valuedouble ) || it->valuedouble < t_min || it->valuedouble > t_max ) {

    snprintf( t_msg, t_size, "%s must be a number from %g to %g", t_path, (double)t_min, (double)t_max );
    return false;
  }
  *t_out = (float)it->valuedouble;
  return true;
}

static bool patchName( settings_t * t_s, const cJSON * t_patch, char * t_msg, size_t t_size ) {

  const cJSON * it = cJSON_GetObjectItemCaseSensitive( t_patch, "name" );
  if ( !it ) {

    return true;
  }
  size_t n = cJSON_IsString( it ) ? strlen( it->valuestring ) : 0;
  bool   ok = n >= 1 && n <= kSettingsNameMax;
  for ( size_t k = 0; ok && k < n; ++k ) {

    ok = it->valuestring[k] >= 0x20 && it->valuestring[k] < 0x7F;  // printable ASCII: it is the Bluetooth name
  }
  if ( !ok ) {

    snprintf( t_msg, t_size, "name must be 1 to %d printable ASCII characters", kSettingsNameMax );
    return false;
  }
  strCopy( t_s->name, sizeof t_s->name, it->valuestring );
  return true;
}

static bool patchCells( settings_t * t_s, const cJSON * t_protect, char * t_msg, size_t t_size ) {

  const cJSON * it = cJSON_GetObjectItemCaseSensitive( t_protect, "cells" );
  if ( !it ) {

    return true;
  }
  if ( cJSON_IsString( it ) && 0 == strcmp( it->valuestring, "auto" ) ) {

    t_s->cells = 0;
    return true;
  }
  if ( !jsonIsInt( it ) || it->valuedouble < 3 || it->valuedouble > 7 ) {

    snprintf( t_msg, t_size, "protect.cells must be \"auto\" or 3 to 7" );
    return false;
  }
  t_s->cells = (uint8_t)it->valuedouble;
  return true;
}

static bool patchBle( settings_t * t_s, const cJSON * t_patch, char * t_msg, size_t t_size ) {

  const char * mode = jsonStr( cJSON_GetObjectItemCaseSensitive( t_patch, "ble" ), "mode", NULL );
  if ( !mode ) {

    return true;
  }
  for ( uint8_t k = 0; k < BLE_MODE_COUNT; ++k ) {

    if ( 0 == strcmp( mode, kBleModes[k] ) ) {

      t_s->bleMode = k;
      return true;
    }
  }
  snprintf( t_msg, t_size, "ble.mode must be \"always\", \"button\" or \"off\"" );
  return false;
}

// protect, power and ble are objects when present, and ble.mode is text.
static bool groupsOk( const cJSON * t_patch, char * t_msg, size_t t_size ) {

  static const char * const kGroups[] = { "protect", "power", "ble" };
  for ( size_t k = 0; k < sizeof kGroups / sizeof kGroups[0]; ++k ) {

    const cJSON * g = cJSON_GetObjectItemCaseSensitive( t_patch, kGroups[k] );
    if ( g && !cJSON_IsObject( g ) ) {

      snprintf( t_msg, t_size, "%s must be an object", kGroups[k] );
      return false;
    }
  }
  const cJSON * mode = cJSON_GetObjectItemCaseSensitive( cJSON_GetObjectItemCaseSensitive( t_patch, "ble" ), "mode" );
  if ( mode && !cJSON_IsString( mode ) ) {

    snprintf( t_msg, t_size, "ble.mode must be \"always\", \"button\" or \"off\"" );
    return false;
  }
  return true;
}

err_t storageSettingsPatch( settings_t * t_s, const cJSON * t_patch, char * t_msg, size_t t_size ) {

  settings_t    s       = *t_s;
  const cJSON * protect = cJSON_GetObjectItemCaseSensitive( t_patch, "protect" );
  const cJSON * power   = cJSON_GetObjectItemCaseSensitive( t_patch, "power" );
  float         sleep   = s.sleepAfterMin;
  float         peakMs  = s.peakMs;
  bool ok = cJSON_IsObject( t_patch ) && groupsOk( t_patch, t_msg, t_size ) && patchName( &s, t_patch, t_msg, t_size ) &&
            patchNum( protect, "current_a", 1, 24, &s.currentA, t_msg, t_size, "protect.current_a" ) &&
            patchNum( protect, "peak_a", 1, kSafetyPeakAMax, &s.peakA, t_msg, t_size, "protect.peak_a" ) &&
            patchNum( protect, "peak_ms", 0, kSafetyPeakMsMax, &peakMs, t_msg, t_size, "protect.peak_ms" ) &&
            patchCells( &s, protect, t_msg, t_size ) &&
            patchNum( protect, "cell_min_v", 2.5f, 3.7f, &s.cellMinV, t_msg, t_size, "protect.cell_min_v" ) &&
            patchNum( protect, "ntc_max_c", 40, 120, &s.ntcMaxC, t_msg, t_size, "protect.ntc_max_c" ) &&
            patchNum( power, "sleep_after_min", 0, 240, &sleep, t_msg, t_size, "power.sleep_after_min" ) &&
            patchBle( &s, t_patch, t_msg, t_size );
  if ( !ok ) {

    if ( !cJSON_IsObject( t_patch ) ) {

      snprintf( t_msg, t_size, "settings must be an object" );
    }
    return ERR_BAD_ARGS;
  }
  if ( s.peakA < s.currentA ) {

    snprintf( t_msg, t_size, "protect.peak_a (%.1f A) must not be below protect.current_a (%.1f A)", (double)s.peakA,
              (double)s.currentA );
    return ERR_BAD_ARGS;
  }
  s.sleepAfterMin = (uint16_t)lroundf( sleep );
  s.peakMs        = (uint16_t)lroundf( peakMs );
  *t_s            = s;
  return ERR_OK;
}

err_t storageSettingsLoad( settings_t * t_out ) {

  char * text;
  size_t len;
  storageSettingsDefaults( t_out );
  err_t err = storageRead( "/sys", "settings", kSettingsMax, &text, &len );
  if ( ERR_OK != err ) {

    return err;
  }
  cJSON * root = jsonParse( text, len );
  char    msg[96];
  if ( !root || ERR_OK != storageSettingsPatch( t_out, root, msg, sizeof msg ) ) {

    storageSettingsDefaults( t_out );  // a damaged file must not leave half-applied settings
    err = ERR_STORAGE;
  }
  cJSON_Delete( root );
  memFree( text );
  return err;
}

err_t storageSettingsSave( const settings_t * t_s ) {

  cJSON * json = storageSettingsJson( t_s );
  char *  text = jsonPrint( json );
  err_t   err  = text ? halFsWrite( kSettingsPath, text, strlen( text ) ) : ERR_NO_MEMORY;
  memFree( text );
  cJSON_Delete( json );
  return err;
}

// ---------------------------------------------------------------- documents

static bool makePath( const char * t_dir, const char * t_id, char * t_out ) {

  return snprintf( t_out, kPathMax, "%s/%s.json", t_dir, t_id ) < kPathMax && t_id[0] && !strchr( t_id, '/' );
}

err_t storageRead( const char * t_dir, const char * t_id, size_t t_max, char ** t_text, size_t * t_len ) {

  char path[kPathMax];
  *t_text = NULL;
  *t_len  = 0;
  if ( !makePath( t_dir, t_id, path ) ) {

    return ERR_BAD_ARGS;
  }
  char * buf = memAlloc( t_max + 1, MEM_BIG );
  if ( !buf ) {

    return ERR_NO_MEMORY;
  }
  size_t n   = 0;
  err_t  err = halFsRead( path, buf, t_max, &n );
  if ( ERR_OK != err ) {

    memFree( buf );
    return err;
  }
  buf[n]  = 0;
  *t_text = buf;
  *t_len  = n;
  return ERR_OK;
}

err_t storageWrite( const char * t_dir, const char * t_id, const char * t_text, size_t t_len ) {

  char path[kPathMax];
  return makePath( t_dir, t_id, path ) ? halFsWrite( path, t_text, t_len ) : ERR_BAD_ARGS;
}

err_t storageRemove( const char * t_dir, const char * t_id ) {

  char path[kPathMax];
  return makePath( t_dir, t_id, path ) ? halFsRemove( path ) : ERR_BAD_ARGS;
}

typedef struct {
  void ( *fn )( void * t_ctx, const char * t_id, size_t t_size );
  void * ctx;
} list_ctx_t;

static void listOne( void * t_ctx, const char * t_name, size_t t_size ) {

  const list_ctx_t * c   = t_ctx;
  size_t             n   = strlen( t_name );
  char               id[kPathMax];
  if ( n > 5 && n - 5 < sizeof id && 0 == strcmp( t_name + n - 5, ".json" ) ) {

    memcpy( id, t_name, n - 5 );
    id[n - 5] = 0;
    c->fn( c->ctx, id, t_size );
  }
}

err_t storageList( const char * t_dir, void ( *t_fn )( void * t_ctx, const char * t_id, size_t t_size ), void * t_ctx ) {

  list_ctx_t c = { t_fn, t_ctx };
  return halFsList( t_dir, listOne, &c );
}

// ---------------------------------------------------------------- binary files

static bool makeBinPath( const char * t_dir, const char * t_id, const char * t_ext, char * t_out ) {

  return snprintf( t_out, kPathMax, "%s/%s%s", t_dir, t_id, t_ext ) < kPathMax && t_id[0] && !strchr( t_id, '/' );
}

err_t storageReadBin( const char * t_dir, const char * t_id, const char * t_ext, size_t t_max, uint8_t ** t_buf,
                      size_t * t_len ) {

  char path[kPathMax];
  *t_buf = NULL;
  *t_len = 0;
  if ( !makeBinPath( t_dir, t_id, t_ext, path ) ) {

    return ERR_BAD_ARGS;
  }
  uint8_t * buf = memAlloc( t_max ? t_max : 1, MEM_BIG );
  if ( !buf ) {

    return ERR_NO_MEMORY;
  }
  size_t n   = 0;
  err_t  err = halFsRead( path, buf, t_max, &n );
  if ( ERR_OK != err ) {

    memFree( buf );
    return err;
  }
  *t_buf = buf;
  *t_len = n;
  return ERR_OK;
}

err_t storageWriteBin( const char * t_dir, const char * t_id, const char * t_ext, const uint8_t * t_buf, size_t t_len ) {

  char path[kPathMax];
  return makeBinPath( t_dir, t_id, t_ext, path ) ? halFsWrite( path, t_buf, t_len ) : ERR_BAD_ARGS;
}

err_t storageRemoveBin( const char * t_dir, const char * t_id, const char * t_ext ) {

  char path[kPathMax];
  return makeBinPath( t_dir, t_id, t_ext, path ) ? halFsRemove( path ) : ERR_BAD_ARGS;
}

typedef struct {
  const char * name;
  size_t       size;
  bool         found;
} size_ctx_t;

static void sizeOne( void * t_ctx, const char * t_name, size_t t_size ) {

  size_ctx_t * c = t_ctx;
  if ( 0 == strcmp( t_name, c->name ) ) {

    c->size  = t_size;
    c->found = true;
  }
}

err_t storageSizeBin( const char * t_dir, const char * t_id, const char * t_ext, size_t * t_size ) {

  char name[kPathMax];
  *t_size = 0;
  if ( snprintf( name, sizeof name, "%s%s", t_id, t_ext ) >= (int)sizeof name || !t_id[0] || strchr( t_id, '/' ) ) {

    return ERR_BAD_ARGS;
  }
  size_ctx_t c   = { name, 0, false };
  err_t      err = halFsList( t_dir, sizeOne, &c );
  *t_size        = c.size;
  return ERR_OK != err ? err : c.found ? ERR_OK : ERR_NOT_FOUND;
}

err_t storageActiveGet( char * t_id, size_t t_size ) {

  char   buf[48];
  size_t n   = 0;
  err_t  err = halFsRead( kActivePath, buf, sizeof buf - 1, &n );
  if ( ERR_OK != err ) {

    return ERR_TOO_LARGE == err ? ERR_STORAGE : err;
  }
  while ( n && ( '\n' == buf[n - 1] || ' ' == buf[n - 1] ) ) {

    n--;
  }
  buf[n] = 0;
  if ( !n ) {

    return ERR_NOT_FOUND;
  }
  strCopy( t_id, t_size, buf );
  return ERR_OK;
}

err_t storageActiveSet( const char * t_id ) { return halFsWrite( kActivePath, t_id, strlen( t_id ) ); }

err_t storageUsage( size_t * t_total, size_t * t_used ) { return halFsFree( t_total, t_used ); }

err_t storageFormat( void ) { return halFsFormat(); }
