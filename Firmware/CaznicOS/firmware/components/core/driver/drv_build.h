// drv_build.h – Working state of the driver loader shared by its parts: drv_load (file structure and symbols),
// drv_compile (ops, templates, expressions, static analysis) and drv_desc (node type descriptor).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "base/err.h"
#include "driver/drv_model.h"

enum { kDrvNameMax = 16 };

typedef struct {
  drv_model_t * m;
  problems_t *  p;
  const cJSON * root;
  uint16_t      errors;                              // problems added by the loader
  // names that only the compiler needs
  char          locals[kDrvMaxLocals][kDrvNameMax + 1];
  char          named[kDrvMaxNamed][kDrvNameMax + 1];  // named sequences, index = seq id − DRV_SEQ_NAMED
  char          params[kDrvMaxParams][kDrvNameMax + 1];
  char          vars[kDrvMaxVars][kDrvNameMax + 1];
  uint8_t       depth;                               // op lists being collected or compiled (recursion bound)
  bool          paramsOnly;                          // expressions may name parameters only (safe bytes)
  // growable arrays (counts live here, the arrays in the model)
  uint16_t      tplCount, tplCap, segCount, segCap, setCount, setCap, exprCount, exprCap;
  uint32_t      codeLen, codeCap, strLen, strCap;
} drv_build_t;

// Adds a problem at a JSON pointer path (column 0 = none) and counts it.
void drvFail( drv_build_t * t_b, const char * t_path, int t_col, const char * t_fmt, ... )
  __attribute__( ( format( printf, 4, 5 ) ) );

// Appends a string to the model's string pool; returns its offset (0 = "" on failure).
uint16_t drvAddString( drv_build_t * t_b, const char * t_s );

// Parses an I2C address string such as "0x44" (numbers are refused). False unless it is 0x03–0x77.
bool drvParseAddr( const cJSON * t_v, uint8_t * t_out );

// True if t_v is absent or an object (so every member has a name); otherwise adds "t_path must be an object of …".
bool drvMembers( drv_build_t * t_b, const cJSON * t_v, const char * t_path, const char * t_what );

// ---------------------------------------------------------------- drv_compile
// Collects buffer names and sizes, locals (set targets, repeat counters, `page`) from every op array. Returns false
// if a limit was exceeded (problems added).
bool drvCollectSymbols( drv_build_t * t_b );

// Compiles every sequence of the file into the model's op array.
void drvCompileSequences( drv_build_t * t_b );

// Static analysis over the compiled ops: recursion, depth, worst-case durations against the budgets.
void drvAnalyse( drv_build_t * t_b );

// ---------------------------------------------------------------- drv_desc
// Generates the node type descriptor (t_b->m->descriptor) and checks it with the catalog's descriptor rules.
void drvBuildDescriptor( drv_build_t * t_b );
