// limits.h – Static limits of the core (PLAN §3.5, §4.6, §5.4, §6.1).
// All are integer constant expressions (enum) so they can size arrays; change them only together with the docs.
#pragma once

enum {
  // Graph (PLAN §3.5, §4.6)
  kMaxNodes        = 64,    // nodes per configuration
  kMaxLinks        = 160,   // links per configuration
  kMaxDriverNodes  = 8,     // I2C driver instances per configuration
  kMaxLedPixels    = 256,   // pixels on the LED output J60
  kMaxConfigBytes  = 32768, // size of one configuration document
  kMaxConfigs      = 16,    // stored configurations
  kIdMax           = 16,    // characters of a node id ([a-z][a-z0-9_]{0,15})
  kTypeMax         = 31,    // characters of a node type ("drv:" + driver id)
  kCfgIdMax        = 32,    // characters of a configuration id ([a-z0-9-]{1,32})
  kCfgNameMax      = 40,    // characters of a configuration name
  kCfgNoteMax      = 200,   // characters of a configuration note
  kTextMax         = 32,    // characters of a text value or text parameter
  kExprTextMax     = 160,   // characters of an expression parameter
  kNumListMax      = 8,     // numbers in a num_list parameter
  kMaxPortsPerNode = 24,    // inputs + outputs of one node type
  kPortGroupMax    = 8,     // inputs of one collecting input ("group")
  kPortGroupNameMax = 24,   // characters of a group name
  kMaxParamsPerNode = 20,   // parameters of one node type (16 driver params + addr, mux_ch, text_size)
  kMaxSettings     = 32,    // pinned settings per configuration
  kMaxOverrides    = 16,    // simultaneously forced ports

  // Drivers (PLAN §5.4, §5.7)
  kMaxDriverBytes      = 16384, // size of one driver file
  kMaxInstalledDrivers = 48,    // drivers stored in /drv
  kMaxCatalogTypes     = 128,   // node types in the catalog (native + bundled + installed)

  // Code blocks (M23 contract §2.8, §2.11)
  kMaxWasmBytes    = 196608,  // one module (kVmWasmMax)
  kMaxCodeNodes    = 6,       // code blocks per configuration (they count as driver nodes too)
  kMaxCodePackages = 4,       // different code packages per configuration
  kCodeInstallSlack = 8192,   // drv.install keeps this much storage free beyond the module and its manifest

  // Timing (PLAN §3.4)
  kTickMs          = 10,    // graph tick period (100 Hz)
  kSenseStepMs     = 10,    // current sense step (the INA237 itself is read every kBatteryPeriodMs)
  kIoStepMs        = 5,     // io scheduler slot
  kLinkStepMs      = 5,     // link step period
  kSafetyStepMs    = 10,    // safety step period

  // Link protocol (PLAN §6.1, §6.3)
  kLineMax         = 2048,  // maximum line length including the newline
  kXferChunk       = 1024,  // payload bytes per xfer.data / xfer.read chunk
  kXferSlots       = 2,     // staged transfer buffers
  kXferUploadMax   = 196608,// largest upload the app may stage (a code module; each consumer keeps its own cap)
  kXferDownloadMax = 262144,// largest document the device may offer (catalog)
  kXferTtlMs       = 30000, // a staged buffer lives this long after the last access
  kMaxInFlight     = 4,     // requests in flight per link
};
