// drv_vectors.h – Runs a driver's test vectors (PLAN §5.3.4) with the real interpreter against a strict fake bus that
// replays the recorded transcript: every write must match, every read is answered from the transcript, nothing may be
// left over. Used by caznic-tool check-driver, drv.check and the bundled-driver tests. Waits run on a virtual clock.
// Code packages (M23) run through drv_codevec on the back end drv_registry chose; their transcripts use this bus too.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "cJSON.h"
#include "driver/drv_exec.h"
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

// ---------------------------------------------------------------- the transcript bus

// One phase's transcript ("init": ["w 00", "r 12 34"]) replayed by a strict bus.
typedef struct {
  const cJSON * last;      // line taken last
  const cJSON * next;      // next transcript line
  int           line;      // 1-based number of the next line
  const char *  phase;
  uint8_t       mainAddr;
  bool          failed;
  char          msg[128];
} drv_script_t;

// Sets up t_bus (virtual time, clock at 0) to replay t_lines (an array or NULL) of phase t_phase; t_addr is the
// address plain "w" / "r" lines mean on I2C.
void drvScriptBus( drv_script_t * t_s, drv_bus_t * t_bus, const cJSON * t_lines, const char * t_phase, uint8_t t_addr );

// After a phase ran with result t_err (t_why: its message): true when the transcript matched and was used up; else
// false with the reason in t_msg ("poll: line 2: …").
bool drvScriptEnd( const drv_script_t * t_s, err_t t_err, const char * t_why, char * t_msg, size_t t_size );
