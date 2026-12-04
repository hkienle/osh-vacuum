// drv_native.h – The native back end of code packages (M23 contract §3 C): packages compiled into the image from the
// same sources as their wasm module (bundled packages with code.native, and on the host the packages of
// CAZNIC_NATIVE_EXTRA for tests and tools). Every cz_* import of caznic_driver.h is a C function here that works on the
// current instance with the semantics of the VM (drvvm.h): the same host callbacks, length limits, traps and
// import-time budgets; a trap or an exhausted budget leaves the package code through longjmp. There is no instruction
// metering: native packages are reviewed. A package's globals are its instance, so it has at most one.
//
// Threading: as drvvm.h, every call runs inside a drv_work job.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "vm/drvvm.h"

typedef struct {
  int ( *detect )( void );
  int ( *init )( void );
  int ( *poll )( void );
  int ( *write )( void );
  void ( *stop )( void );
  int ( *safe )( void );
} drv_native_fns_t;

typedef struct {
  const char *     id;
  const char *     manifest;  // driver.json as compiled in
  size_t           manifestLen;
  const char *     dir;       // host builds: the package directory (caznic-tool reads <dir>/<id>.wasm), else ""
  bool             extra;     // compiled in for tests and tools only: not registered in the catalog
  drv_native_fns_t fns;
} drv_native_pkg_t;

// The packages native_packages.cmake compiled in (a table generated at configure time).
extern const drv_native_pkg_t g_drvNativePkgs[];
extern const size_t           g_drvNativePkgCount;

// A compiled-in package by id (those added with drvNativeAdd first); NULL if there is none.
const drv_native_pkg_t * drvNativeFind( const char * t_id );

// Tests: a package defined in the test itself counts as compiled in (extra, up to 8). The struct must stay valid.
bool drvNativeAdd( const drv_native_pkg_t * t_pkg );
void drvNativeClearAdded( void );

typedef struct drv_native_inst drv_native_inst_t;

// The package's instance; nothing runs yet. NULL with t_res VM_NO_MEMORY while the package already has one.
drv_native_inst_t * drvNativeInstNew( const drv_native_pkg_t * t_pkg, const vm_host_t * t_host, void * t_ctx,
                                      vm_result_t * t_res );

void drvNativeInstFree( drv_native_inst_t * t_i );  // NULL is ignored

// Whether the package defines t_fn.
bool drvNativeHas( const drv_native_pkg_t * t_pkg, vm_fn_t t_fn );

// Calls t_fn with the import-time budget of g_vmBudget[t_fn]; as vmCall (insns stays 0).
vm_status_t drvNativeCall( drv_native_inst_t * t_i, vm_fn_t t_fn, vm_result_t * t_res );
