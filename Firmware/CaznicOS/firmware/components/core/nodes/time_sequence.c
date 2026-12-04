// time_sequence.c – Sequence (proposal §4.2): up to eight steps, each a value held for a time. Start (on its rising
// edge) begins at step 1, also while running; Stop ends it; with Loop the last step is followed by the first. While
// stopped the output is "Value when stopped".
#include <math.h>

#include "nodes/nodes.h"

enum { kSeqMax = 8 };
enum { IN_START, IN_STOP };
enum { OUT_VALUE, OUT_RUNNING, OUT_STEP, OUT_DONE };

typedef struct {
  bool     lastStart;
  bool     lastStop;
  uint8_t  step;       // 1–8 while running, 0 stopped
  uint32_t stepTicks;  // ticks spent in the current step
} sequence_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Sequence",
  "category": "time",
  "summary": "Runs up to eight steps of a value and a time, started by a pulse, e.g. 100 % for 3 s, then 50 %.",
  "search": [ "sequence", "sequenz", "program", "programm", "steps", "schritte", "ablauf", "script", "timeline", "cycle" ],
  "inputs": [
    { "id": "start", "name": "Start", "type": "bool", "info": "Turning on starts at step 1 (also while running)." },
    { "id": "stop", "name": "Stop", "type": "bool", "info": "Turning on stops the sequence." }
  ],
  "outputs": [
    { "id": "value", "name": "Value", "type": "num" },
    { "id": "running", "name": "Running", "type": "bool" },
    { "id": "step", "name": "Step", "type": "num", "expert": true, "info": "1–8 while running, 0 when stopped." },
    { "id": "done", "name": "Done", "type": "bool", "pulse": true, "info": "A pulse when the last step ended (not with Loop)." }
  ],
  "params": [
    { "id": "count", "name": "Steps", "type": "num", "default": 2, "min": 1, "max": 8, "step": 1 },
    { "id": "loop", "name": "Loop", "type": "bool", "default": false, "info": "Starts again after the last step, until Stop." },
    { "id": "idle", "name": "Value when stopped", "type": "num", "default": 0 },
    { "id": "v1", "name": "Step 1 value", "type": "num", "default": 100 },
    { "id": "t1", "name": "Step 1 time", "type": "num", "default": 3, "min": 0.01, "step": 0.1, "unit": "s" },
    { "id": "v2", "name": "Step 2 value", "type": "num", "default": 50, "show_if": { "param": "count", "is": [ 2, 3, 4, 5, 6, 7, 8 ] } },
    { "id": "t2", "name": "Step 2 time", "type": "num", "default": 3, "min": 0.01, "step": 0.1, "unit": "s", "show_if": { "param": "count", "is": [ 2, 3, 4, 5, 6, 7, 8 ] } },
    { "id": "v3", "name": "Step 3 value", "type": "num", "default": 25, "show_if": { "param": "count", "is": [ 3, 4, 5, 6, 7, 8 ] } },
    { "id": "t3", "name": "Step 3 time", "type": "num", "default": 3, "min": 0.01, "step": 0.1, "unit": "s", "show_if": { "param": "count", "is": [ 3, 4, 5, 6, 7, 8 ] } },
    { "id": "v4", "name": "Step 4 value", "type": "num", "default": 0, "show_if": { "param": "count", "is": [ 4, 5, 6, 7, 8 ] } },
    { "id": "t4", "name": "Step 4 time", "type": "num", "default": 3, "min": 0.01, "step": 0.1, "unit": "s", "show_if": { "param": "count", "is": [ 4, 5, 6, 7, 8 ] } },
    { "id": "v5", "name": "Step 5 value", "type": "num", "default": 0, "show_if": { "param": "count", "is": [ 5, 6, 7, 8 ] } },
    { "id": "t5", "name": "Step 5 time", "type": "num", "default": 3, "min": 0.01, "step": 0.1, "unit": "s", "show_if": { "param": "count", "is": [ 5, 6, 7, 8 ] } },
    { "id": "v6", "name": "Step 6 value", "type": "num", "default": 0, "show_if": { "param": "count", "is": [ 6, 7, 8 ] } },
    { "id": "t6", "name": "Step 6 time", "type": "num", "default": 3, "min": 0.01, "step": 0.1, "unit": "s", "show_if": { "param": "count", "is": [ 6, 7, 8 ] } },
    { "id": "v7", "name": "Step 7 value", "type": "num", "default": 0, "show_if": { "param": "count", "is": [ 7, 8 ] } },
    { "id": "t7", "name": "Step 7 time", "type": "num", "default": 3, "min": 0.01, "step": 0.1, "unit": "s", "show_if": { "param": "count", "is": [ 7, 8 ] } },
    { "id": "v8", "name": "Step 8 value", "type": "num", "default": 0, "show_if": { "param": "count", "is": [ 8 ] } },
    { "id": "t8", "name": "Step 8 time", "type": "num", "default": 3, "min": 0.01, "step": 0.1, "unit": "s", "show_if": { "param": "count", "is": [ 8 ] } }
  ]
} );

static float stepParam( const node_ctx_t * t_n, char t_kind, uint8_t t_step ) {

  char id[4] = { t_kind, (char)( '0' + t_step ), 0, 0 };
  return paramNum( t_n, id );
}

static void sequenceTick( node_ctx_t * t_n ) {

  sequence_state_t * st    = t_n->state;
  uint8_t            count = (uint8_t)nodeClamp( roundf( paramNum( t_n, "count" ) ), 1, kSeqMax );
  bool               start = inBool( t_n, IN_START );
  bool               stop  = inBool( t_n, IN_STOP );
  bool               done  = false;
  if ( stop && !st->lastStop ) {

    st->step = 0;
  } else if ( start && !st->lastStart ) {

    st->step      = 1;
    st->stepTicks = 0;
  } else if ( st->step ) {

    st->stepTicks++;
    float need = fmaxf( roundf( stepParam( t_n, 't', st->step ) * 1000.0f / kTickMs ), 1 );  // whole ticks
    if ( (float)st->stepTicks >= need ) {

      st->stepTicks = 0;
      if ( st->step < count ) {

        st->step++;
      } else if ( paramBool( t_n, "loop" ) ) {

        st->step = 1;
      } else {

        st->step = 0;
        done     = true;
      }
    }
  }
  if ( st->step > count ) {  // Steps was lowered while running

    st->step = 0;
  }
  st->lastStart = start;
  st->lastStop  = stop;
  outNum( t_n, OUT_VALUE, st->step ? stepParam( t_n, 'v', st->step ) : paramNum( t_n, "idle" ) );
  outBool( t_n, OUT_RUNNING, st->step != 0 );
  outNum( t_n, OUT_STEP, st->step );
  outBool( t_n, OUT_DONE, done );
}

const node_type_t g_node_sequence = {
  .type       = "sequence",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( sequence_state_t ),
  .tick       = sequenceTick,
};
