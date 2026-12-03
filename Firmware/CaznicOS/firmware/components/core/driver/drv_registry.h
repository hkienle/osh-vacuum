// drv_registry.h – The drivers a device knows (PLAN §5.7): bundled files compiled into the image and installed files,
// version precedence, and registration of each as node type `drv:<id>` in the catalog. Storage of installed files is
// the caller's job (storage service); this module keeps the in-memory view.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "base/err.h"
#include "caznic/core.h"
#include "driver/drv_model.h"

typedef enum { DRV_SRC_BUNDLED = 0, DRV_SRC_INSTALLED } drv_source_t;

typedef struct {
  char         id[kDrvIdMax + 1];
  char         version[24];
  char         name[25];
  char         kind[12];
  uint8_t      source;          // drv_source_t of the registered version
  const char * bundledText;     // bundled file (NULL if none); used by drv.read and to restore after drv.remove
  size_t       bundledLen;
  char         bundledVersion[24];
} drv_record_t;

typedef struct {
  char id[kDrvIdMax + 1];
  char version[24];
  bool replaced;  // a version was registered before
} drv_install_t;

// Forgets all records (the catalog is reset separately).
void drvRegistryInit( void );

// Loads and registers every bundled file. Invalid files are logged and skipped. Returns the number of failures.
int drvRegistryLoadBundled( const core_file_t * t_files, size_t t_count, problems_t * t_problems );

// Loads a driver file and registers it as installed. Refused with ERR_EXISTS when the registered version is equal or
// higher, unless t_force. ERR_INVALID_DRIVER (problems with paths) when the file does not load.
err_t drvRegistryInstall( const char * t_text, size_t t_len, bool t_force, drv_install_t * t_out, problems_t * t_problems );

// Removes an installed driver; the bundled version (if any) is registered again. ERR_NOT_FOUND, ERR_IN_USE (a compiled
// graph holds the node type) or ERR_REFUSED (bundled drivers cannot be removed).
err_t drvRegistryRemove( const char * t_id );

size_t               drvRegistryCount( void );
const drv_record_t * drvRegistryAt( size_t t_index );
const drv_record_t * drvRegistryFind( const char * t_id );

// True while a compiled graph (active, queued or retired) uses `drv:<id>`.
bool drvRegistryInUse( const char * t_id );

// The registered model of a driver, NULL if unknown.
const drv_model_t * drvRegistryModel( const char * t_id );
