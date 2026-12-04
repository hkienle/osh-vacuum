// drv_vectors.h – Runs a driver's test vectors (PLAN §5.3.4) with the real interpreter against a strict fake bus that
// replays the recorded transcript: every write must match, every read is answered from the transcript, nothing may be
// left over. Used by caznic-tool check-driver, drv.check and the bundled-driver tests. Waits run on a virtual clock.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "driver/drv_model.h"

typedef struct {
  char name[48];
  bool pass;
  char msg[128];  // why it failed ("poll: line 2: expected w FD, driver wrote FE"), "" when it passed
} drv_vector_result_t;

// Runs every vector of a model loaded with tests (drvLoad t_keepTests). Writes up to t_cap results and the number of
// vectors to *t_count. Returns the number of failed vectors.
int drvVectorsRun( const drv_model_t * t_m, drv_vector_result_t * t_out, int t_cap, int * t_count );

// Runs the vectors until one fails: returns its index (its result in *t_out), or -1 when every vector passes.
int drvVectorsFirstFailure( const drv_model_t * t_m, drv_vector_result_t * t_out );
