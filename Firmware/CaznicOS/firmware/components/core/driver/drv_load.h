// drv_load.h – Driver file → model (PLAN §5.4 "Load"): structure and limit checks, symbol tables, byte templates and
// expressions compiled, static analysis (depth, recursion, time budget, addresses), node type descriptor generated.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "base/err.h"
#include "driver/drv_model.h"

// Loads a driver file. On success *t_out is a new model (free with drvModelFree) and ERR_OK is returned. Otherwise
// ERR_INVALID_DRIVER (or ERR_TOO_LARGE / ERR_NO_MEMORY) and every problem is in t_problems with rule "driver", a JSON
// pointer path ("/poll/ops/4/set/humidity") and, inside expressions and templates, a 1-based column.
// t_keepTests keeps the `tests` array in the model for drvVectorsRun.
err_t drvLoad( const char * t_text, size_t t_len, bool t_keepTests, drv_model_t ** t_out, problems_t * t_problems );

void drvModelFree( drv_model_t * t_m );

// Compares two semantic versions "MAJOR.MINOR.PATCH" (a pre-release suffix sorts before the release).
// Returns <0, 0 or >0. Invalid strings sort before valid ones.
int  drvVersionCompare( const char * t_a, const char * t_b );
bool drvVersionValid( const char * t_v );

// Name of a sequence for errors and traces ("poll", "init", "pixels").
const char * drvSeqName( const drv_model_t * t_m, uint16_t t_seq );

// Code packages: records how the package runs (drv_registry decides) in the model and in its descriptor's
// driver.code block. Call before the descriptor is handed to the catalog.
void drvModelSetBackend( drv_model_t * t_m, uint8_t t_backend, uint32_t t_bytes );
