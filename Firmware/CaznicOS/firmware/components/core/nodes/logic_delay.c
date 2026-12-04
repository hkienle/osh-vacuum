// logic_delay.c – Delay: the output turns on after the input was on for on_ms and off after it was off for off_ms
// (PLAN §4.5 Time), e.g. a run-on time for the brush. An invalid input counts as off.
#include "nodes/nodes.h"

enum { IN_IN };
enum { OUT_OUT };

typedef struct {
  bool     out;
  bool     last;     // input of the previous tick
  uint32_t sinceMs;  // when the input last changed
} delay_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Delay",
  "category": "time",
  "summary": "Switches on and off later than its input, e.g. lets the brush run on for a moment.",
  "search": [ "delay", "verzögerung", "wait", "warten", "debounce", "entprellen", "timer" ],
  "inputs": [ { "id": "in", "name": "In", "type": "bool" } ],
  "outputs": [ { "id": "out", "name": "Out", "type": "bool" } ],
  "params": [
    { "id": "on_ms", "name": "On delay", "type": "num", "default": 0, "min": 0, "max": 3600000, "unit": "ms" },
    { "id": "off_ms", "name": "Off delay", "type": "num", "default": 0, "min": 0, "max": 3600000, "unit": "ms", "setting": true }
  ]
} );

static void delayTick( node_ctx_t * t_n ) {

  delay_state_t * st  = t_n->state;
  bool            in  = inBool( t_n, IN_IN );
  uint32_t        now = tickMs( t_n );
  if ( in != st->last ) {

    st->last    = in;
    st->sinceMs = now;
  }
  float held = (float)( now - st->sinceMs );
  if ( in != st->out && held >= paramNum( t_n, in ? "on_ms" : "off_ms" ) ) {

    st->out = in;
  }
  outBool( t_n, OUT_OUT, st->out );
}

const node_type_t g_node_delay = {
  .type       = "delay",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( delay_state_t ),
  .tick       = delayTick,
};
