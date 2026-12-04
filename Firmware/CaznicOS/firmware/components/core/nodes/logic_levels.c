// logic_levels.c – Levels: steps through a list of 1–8 values on rising edges (PLAN §4.5 Logic); the PLUS / MINUS
// speed-stage node. `reset` (level) returns to the start index. `set` jumps to a stage whenever its (rounded) value
// changes, e.g. from Remember to start at the last stage. A shorter list set live keeps the index in range.
#include <math.h>

#include "nodes/nodes.h"

enum { IN_UP, IN_DOWN, IN_RESET, IN_SET };
enum { OUT_VALUE, OUT_INDEX };

typedef struct {
  uint8_t index;
  bool    lastUp;
  bool    lastDown;
  bool    setKnown;  // lastSet holds a valid `set`
  float   lastSet;
} levels_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Levels",
  "category": "logic",
  "summary": "Steps through a list of values, e.g. three speed stages for PLUS and MINUS.",
  "search": [ "levels", "stufen", "stages", "speed", "steps", "counter", "up down", "plus minus" ],
  "inputs": [
    { "id": "up", "name": "Up", "type": "bool" },
    { "id": "down", "name": "Down", "type": "bool" },
    { "id": "reset", "name": "Reset", "type": "bool" },
    { "id": "set", "name": "Set stage", "type": "num", "info": "Jumps to this stage (from 0) whenever it changes, e.g. from Remember to start at the last stage." }
  ],
  "outputs": [
    { "id": "value", "name": "Value", "type": "num", "widget": "bar" },
    { "id": "index", "name": "Stage", "type": "num", "info": "Position in the list, starting at 0." }
  ],
  "params": [
    { "id": "levels", "name": "Levels", "type": "num_list", "default": [ 30, 60, 100 ], "setting": true,
      "info": "1 to 8 values, stepped through in order." },
    { "id": "start", "name": "Start stage", "type": "num", "default": 0, "min": 0, "max": 7, "step": 1,
      "info": "Position in the list at start, counting from 0." },
    { "id": "wrap", "name": "Wrap around", "type": "bool", "default": false }
  ]
} );

static uint8_t levelsLast( const node_ctx_t * t_n ) {

  const param_val_t * list = paramGet( t_n, "levels" );
  return (uint8_t)( list && list->listLen ? list->listLen - 1 : 0 );
}

static err_t levelsInit( node_ctx_t * t_n ) {

  levels_state_t * st = t_n->state;
  st->index           = (uint8_t)nodeClamp( paramNum( t_n, "start" ), 0, levelsLast( t_n ) );
  return ERR_OK;
}

static err_t levelsParam( node_ctx_t * t_n, const char * t_id ) {

  (void)t_id;
  levels_state_t * st = t_n->state;
  st->index           = st->index > levelsLast( t_n ) ? levelsLast( t_n ) : st->index;
  return ERR_OK;
}

static uint8_t levelsStep( const node_ctx_t * t_n, uint8_t t_index, bool t_up ) {

  uint8_t last = levelsLast( t_n );
  bool    wrap = paramBool( t_n, "wrap" );
  if ( t_up ) {

    return t_index < last ? t_index + 1 : ( wrap ? 0 : last );
  }
  return t_index > 0 ? t_index - 1 : ( wrap ? last : 0 );
}

static void levelsTick( node_ctx_t * t_n ) {

  levels_state_t * st   = t_n->state;
  bool             up   = nodeRising( &st->lastUp, inBool( t_n, IN_UP ) );
  bool             down = nodeRising( &st->lastDown, inBool( t_n, IN_DOWN ) );
  float            set  = inConnected( t_n, IN_SET ) ? inNum( t_n, IN_SET ) : NAN;  // unconnected: no jumps
  bool             jump = !isnan( set ) && ( !st->setKnown || roundf( set ) != roundf( st->lastSet ) );
  st->setKnown          = !isnan( set );
  st->lastSet           = set;
  if ( inBool( t_n, IN_RESET ) ) {

    levelsInit( t_n );
  }
  else if ( jump ) {

    st->index = (uint8_t)nodeClamp( roundf( set ), 0, levelsLast( t_n ) );
  }
  else if ( up != down ) {

    st->index = levelsStep( t_n, st->index, up );
  }
  outNum( t_n, OUT_VALUE, paramGet( t_n, "levels" )->list[st->index] );
  outNum( t_n, OUT_INDEX, st->index );
}

const node_type_t g_node_levels = {
  .type       = "levels",
  .rev        = 2,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( levels_state_t ),
  .init       = levelsInit,
  .tick       = levelsTick,
  .param      = levelsParam,
};
