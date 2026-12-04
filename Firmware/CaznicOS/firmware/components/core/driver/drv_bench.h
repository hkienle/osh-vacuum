// drv_bench.h – A free-standing instance of a loaded driver outside any graph: its memory, parameter and input values
// from JSON, outputs as JSON. Used by the test vector runner, drv.test and the detect runs of i2c.scan.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "cJSON.h"
#include "driver/drv_exec.h"
#include "graph/descriptor.h"
#include "graph/params.h"

typedef struct {
  const drv_model_t * m;
  drv_inst_t          inst;      // addr = the model's first address until the caller changes it
  const node_desc_t * desc;      // node type descriptor (parameter checks): parsed here, or the catalog's
  node_desc_t         ownDesc;   // parsed from the model's descriptor (models that are not registered)
  bool                haveDesc;  // ownDesc must be freed
  param_set_t *       params;
} drv_bench_t;

// Allocates the instance memory. A registered model (its descriptor went to the catalog) uses the catalog entry's
// descriptor. False when out of memory or without a descriptor (drvBenchClose must still be called).
bool drvBenchOpen( drv_bench_t * t_b, const drv_model_t * t_m );
void drvBenchClose( drv_bench_t * t_b );

// Parameter defaults, then t_values (an object of parameter id → value, or NULL), into the number slots. False with a
// message on an unknown parameter or a bad value.
bool drvBenchParams( drv_bench_t * t_b, const cJSON * t_values, char * t_msg, size_t t_size );

// Input values (object of input id → number, bool or "#RRGGBB", or NULL). False with a message.
bool drvBenchInputs( drv_bench_t * t_b, const cJSON * t_values, char * t_msg, size_t t_size );

// The outputs as an object: numbers, booleans, "#RRGGBB"; null while invalid.
cJSON * drvBenchOutputs( const drv_bench_t * t_b );
