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
  uint8_t       pageSlot;                            // local `page` (fb_pages), 0xFF = none
  // growable arrays (counts live here, the arrays in the model)
  uint16_t      tplCount, tplCap, segCount, segCap, setCount, setCap, exprCount, exprCap, opCap;
  uint32_t      codeLen, codeCap, strLen, strCap;
} drv_build_t;

// Adds a problem at a JSON pointer path (column 0 = none) and counts it.
void drvFail( drv_build_t * t_b, const char * t_path, int t_col, const char * t_fmt, ... )
  __attribute__( ( format( printf, 4, 5 ) ) );

// Appends a string to the model's string pool; returns its offset (0 = "" on failure).
uint16_t drvAddString( drv_build_t * t_b, const char * t_s );

// Parses an I2C address string "0x44" (or a number). False if not a 7-bit address.
bool drvParseAddr( const cJSON * t_v, uint8_t * t_out );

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
