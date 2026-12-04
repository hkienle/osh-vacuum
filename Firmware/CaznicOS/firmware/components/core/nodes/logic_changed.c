// logic_changed.c – Changed (proposal §4.2): a pulse when a number has moved by at least one step since the last
// pulse, and when it becomes valid. Small wobbles below the step give none.
#include <math.h>

#include "nodes/nodes.h"

enum { IN_VALUE };
enum { OUT_CHANGED, OUT_LAST };

typedef struct {
  bool  known;
  float last;  // the value at the last pulse
} changed_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Changed",
  "category": "logic",
  "summary": "A short pulse when a number changes by at least one step, e.g. to show the battery only when it changes.",
  "search": [ "changed", "change", "geändert", "änderung", "different", "update", "event", "trigger", "on change" ],
  "inputs": [ { "id": "value", "name": "Value", "type": "num" } ],
  "outputs": [
    { "id": "changed", "name": "Changed", "type": "bool", "pulse": true },
    { "id": "last", "name": "Value at the change", "type": "num", "expert": true }
  ],
  "params": [ { "id": "step", "name": "Step", "type": "num", "default": 1, "min": 0, "info": "How far the value must move from the last change. 0: any change." } ]
} );

static void changedTick( node_ctx_t * t_n ) {

  changed_state_t * st = t_n->state;
  float             v  = inNum( t_n, IN_VALUE );
  bool              hit = false;
  if ( isnan( v ) ) {

    st->known = false;
  } else {

    float step = fmaxf( paramNum( t_n, "step" ), 0 );
    hit        = !st->known || ( step > 0 ? fabsf( v - st->last ) >= step : v != st->last );
    if ( hit ) {

      st->known = true;
      st->last  = v;
    }
  }
  outBool( t_n, OUT_CHANGED, hit );
  if ( st->known ) {

    outNum( t_n, OUT_LAST, st->last );
  } else {

    outInvalid( t_n, OUT_LAST );
  }
}

const node_type_t g_node_changed = {
  .type       = "changed",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( changed_state_t ),
  .tick       = changedTick,
};
