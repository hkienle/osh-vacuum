// catalog.h – Registry of node types: native types and driver types (drv:<id>), their parsed descriptors and the
// catalog JSON the app downloads (catalog.get). Entries are reference counted so a driver can be replaced while a
// compiled graph still uses the previous version.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "base/err.h"
#include "graph/node.h"

struct catalog_entry {
  char                type[kTypeMax + 1];
  uint8_t             rev;
  bool                isDriver;
  const node_type_t * vt;         // behaviour: the native type, or the shared driver adapter
  cJSON *             json;       // published descriptor (type, rev, source, …); desc points into it
  node_desc_t         desc;
  uint16_t            stateSize;  // bytes of per-instance state
  void *              model;      // drivers: the loaded driver
  void ( *freeModel )( void * t_model );
  uint32_t            busMaxHz;   // drivers: highest I2C clock the device supports (0 = no limit)
  uint32_t            busMinHz;   // drivers: slowest I2C clock at which its sequences fit their time budgets
  uint16_t            refs;       // compiled graphs holding the entry
  bool                retired;    // no longer listed; freed when refs drops to 0
};

// A driver node type as drv_node hands it over (PLAN §5.4).
typedef struct {
  const char *        type;        // "drv:sht40"
  uint8_t             rev;
  const node_type_t * vt;          // shared adapter (type name and descriptor of vt are not used)
  cJSON *             descriptor;  // generated descriptor incl. the "driver" block; ownership passes to the catalog
  uint16_t            stateSize;
  void *              model;       // ownership passes to the catalog (freed with freeModel)
  void ( *freeModel )( void * t_model );
  uint32_t            busMaxHz;    // the driver's i2c.speed (0 = no limit)
  uint32_t            busMinHz;    // slowest clock at which its sequences fit their time budgets (0 = any)
} catalog_driver_t;

// Empties the catalog. Native types are registered afterwards by nodesRegister() (nodes/nodes.h).
void catalogInit( void );

// Frees every entry that no graph holds (tests and tools call it at exit).
void catalogShutdown( void );

// Registers a native node type. Its descriptor is checked like a driver descriptor; problems are added to
// t_problems (may be NULL) and logged. Returns ERR_OK, ERR_EXISTS, ERR_TOO_LARGE or ERR_INVALID_DRIVER.
err_t catalogAddNative( const node_type_t * t_type, problems_t * t_problems );

// Registers or replaces a driver node type. On failure the descriptor and model are freed. Returns as above.
err_t catalogAddDriver( const catalog_driver_t * t_drv, problems_t * t_problems );

// Removes a type from the catalog (it stays alive while graphs use it). False if unknown.
bool catalogRemove( const char * t_type );

// Lookup by type name; NULL if unknown.
const catalog_entry_t * catalogFind( const char * t_type );

// True if the type talks to an I2C device that may sit at t_addr: one of the addresses in its descriptor's "driver"
// block (driver types, and native types for a Qwiic device such as is31fl3741).
bool catalogHasI2cAddr( const catalog_entry_t * t_e, uint8_t t_addr );

// Listed entries in catalog order (native types in node_list.def order, then drivers in registration order).
uint16_t                catalogCount( void );
const catalog_entry_t * catalogAt( uint16_t t_index );

// Reference counting by compiled graphs (link context only).
void catalogRetain( const catalog_entry_t * t_e );
void catalogRelease( const catalog_entry_t * t_e );

// The catalog as a JSON array of descriptors (new tree; the caller deletes it).
cJSON * catalogJson( void );

// CRC-32 of the printed catalog JSON; changes whenever a type is added, replaced or removed.
uint32_t catalogHash( void );
