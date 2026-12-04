// logic_pulse.c – Timer pulse: on for duration_ms after a rising edge of `trigger` (PLAN §4.5 Time). With
// `retrigger` a new edge during the pulse starts the time again. `remaining` counts down in seconds.
#include "nodes/nodes.h"

enum { IN_TRIGGER };
enum { OUT_OUT, OUT_REMAINING };

typedef struct {
  bool     lastTrigger;
  bool     active;
  uint32_t endMs;
} pulse_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Timer pulse",
  "category": "time",
  "summary": "Stays on for a set time after a press.",
  "search": [ "pulse", "impuls", "one shot", "monoflop", "timer", "nachlauf", "run for" ],
  "inputs": [ { "id": "trigger", "name": "Trigger", "type": "bool" } ],
  "outputs": [
    { "id": "out", "name": "Out", "type": "bool" },
    { "id": "remaining", "name": "Remaining", "type": "num", "unit": "s", "decimals": 1 }
  ],
  "params": [
    { "id": "duration_ms", "name": "Duration", "type": "num", "default": 1000, "min": 0, "max": 3600000, "unit": "ms", "setting": true },
    { "id": "retrigger", "name": "Restart on a new press", "type": "bool", "default": true }
  ]
} );

static void pulseTick( node_ctx_t * t_n ) {

  pulse_state_t * st  = t_n->state;
  uint32_t        now = tickMs( t_n );
  if ( nodeRising( &st->lastTrigger, inBool( t_n, IN_TRIGGER ) ) && ( !st->active || paramBool( t_n, "retrigger" ) ) ) {

    st->active = true;
    st->endMs  = now + (uint32_t)paramNum( t_n, "duration_ms" );
  }
  if ( st->active && (int32_t)( now - st->endMs ) >= 0 ) {

    st->active = false;
  }
  outBool( t_n, OUT_OUT, st->active );
  outNum( t_n, OUT_REMAINING, st->active ? (float)( st->endMs - now ) / 1000.0f : 0.0f );
}

const node_type_t g_node_pulse = {
  .type       = "pulse",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( pulse_state_t ),
  .tick       = pulseTick,
};
