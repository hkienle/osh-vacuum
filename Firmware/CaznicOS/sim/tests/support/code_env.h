// code_env.h – Code packages for the M23 tests, written in C in code_env.c and registered as compiled-in native
// packages (drvNativeAdd). Each has a manifest and a stand-in module (bytes the manifest's wasm_sha256 names); only
// the native back end can run them, so tests register their models with that back end (codeEnvRegister), whether
// or not the build has the VM.
//
//   t_flap  I2C actuator at 0x40 (aux 0x41), the code twin of test_actuator's flap: init w 00 20, write w 06 <pos>,
//           poll w 07 → r 1 → at (and armed), stop w 00 10, drv_safe w FE 01, host safe bytes FD {off}.
//           Input mode: 1 trap, 2 exhausted import time, 3 returns CZ_ERR_RANGE, 4 also writes 09 01 in the poll.
//   t_trap  logic: n counts polls; input mode as above (5 logs a line per poll); drv_init logs "started".
//   t_store logic: count counts polls; last is what drv_stop stored the time before (invalid at first).
//   t_opi / t_ops / t_opu  I2C / SPI / UART actuators whose poll and drv_safe try every import shape of their bus
//           and record the results (the §2.5 hold table).
//   t_spix / t_uartx  SPI and UART sensors with fixed transcripts (vector tests).
//   t_l1 … t_l7  minimal logic packages (validation limits).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/err.h"
#include "driver/drv_model.h"
#include "vm/drvvm.h"

enum { kCodeEnvOps = 8 };

typedef struct {
  int     calls[VM_FN_COUNT];  // t_flap: calls per function
  int     trapInits;           // t_trap: drv_init calls
  int32_t ops[kCodeEnvOps];    // t_op*: results of the last call, in the order of code_env.c
  int     opsCount;
  bool    armed;               // t_op*: cz_armed() in the last call
} code_env_t;

extern code_env_t g_codeEnv;

// Registers every package (earlier additions are cleared) and zeroes g_codeEnv. Call from setUp().
void codeEnvSetUp( void );

// Forgets the added packages. Call from tearDown().
void codeEnvTearDown( void );

// A package's manifest (double quotes) and stand-in module; NULL for an unknown id.
const char *    codeEnvManifest( const char * t_id );
const uint8_t * codeEnvModule( const char * t_id, size_t * t_len );

// Loads a package's manifest (or t_text when not NULL) with its tests, on the native back end. Fails the test on
// problems.
drv_model_t * codeEnvLoad( const char * t_id, const char * t_text );

// Registers a package as node type drv:<id> on the native back end (t_sum: its driver.json from the repository).
void codeEnvRegister( const char * t_id );

// As codeEnvRegister for the given manifest on t_backend (DRV_CODE_WASM with a module of t_bytes bytes, which is
// enough for validation; such a node cannot run without the VM).
void codeEnvRegisterAs( const char * t_text, uint8_t t_backend, uint32_t t_bytes );
