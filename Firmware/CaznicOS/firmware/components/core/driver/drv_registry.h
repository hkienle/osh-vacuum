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
  uint8_t      code;            // code packages: drv_backend_t they run on; DRV_CODE_NONE for declarative drivers
  uint32_t     bytes;           // code packages on the VM: size of /drv/<id>.wasm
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

// Registers the bundled code packages compiled into the image (native, M23 contract §2.11; the extras compiled in for
// tests and tools are not). Returns the number of failures.
int drvRegistryLoadNative( problems_t * t_problems );

// Loads a driver file and registers it as installed. Refused with ERR_EXISTS when the registered version is equal or
// higher, unless t_force. ERR_INVALID_DRIVER (problems with paths) when the file does not load.
err_t drvRegistryInstall( const char * t_text, size_t t_len, bool t_force, drv_install_t * t_out, problems_t * t_problems );

// As drvRegistryInstall for a code package and its module: t_wasm (drv.install; its SHA-256 must be code.wasm_sha256
// and the VM must accept it), or NULL for the installed /drv/<id>.wasm (boot). ERR_UNSUPPORTED when the package can
// run on no back end here. An actuator's vectors run on the back end it gets.
err_t drvRegistryInstallCode( const char * t_text, size_t t_len, const uint8_t * t_wasm, size_t t_wasmLen, bool t_force,
                              drv_install_t * t_out, problems_t * t_problems );

// The back end a code package with id t_id runs on here, DRV_CODE_NONE when none: bundled packages run natively
// only; installed ones in the VM, or natively when this build has no VM but compiled the package in.
uint8_t drvRegistryBackend( const char * t_id, bool t_bundled );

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
