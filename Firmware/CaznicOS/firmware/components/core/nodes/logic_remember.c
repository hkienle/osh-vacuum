// logic_remember.c – Remember (proposal §4.2): keeps a number (or on/off) through power-off. The output is the kept
// value: at the start the one stored for this configuration (else Start value), then the input's last valid value,
// one tick later (a unit delay like Previous value, so it may close a loop: Levels stage → Remember → Levels set).
// Kept values are written to flash at most every 10 s and before sleep (services/remember.h).
#include <math.h>
#include <string.h>

#include "nodes/nodes.h"
#include "services/remember.h"

enum { IN_IN };
enum { OUT_OUT };

typedef struct {
  char  cfg[kCfgIdMax + 1];  // the configuration the value belongs to
  float value;
} remember_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Remember",
  "category": "logic",
  "breaks_loops": true,
  "summary": "Keeps a number or on/off through switching off, e.g. the last speed stage.",
  "info": "The output is the kept value, one tick after the input changed. After switching on it is the value from before, until the input changes it.",
  "search": [ "remember", "merken", "memory", "speicher", "keep", "store", "save", "persist", "variable", "last", "letzte" ],
  "inputs": [ { "id": "in", "name": "Value", "type": "num" } ],
  "outputs": [ { "id": "out", "name": "Kept", "type": "num" } ],
  "params": [ { "id": "start", "name": "Start value", "type": "num", "default": 0, "info": "The output before anything was kept." } ]
} );

static void load( node_ctx_t * t_n ) {

  remember_state_t * st = t_n->state;
  if ( !rememberGet( t_n->cfgId, t_n->id, &st->value ) ) {

    st->value = paramNum( t_n, "start" );
  }
}

static err_t rememberInitHook( node_ctx_t * t_n ) {

  remember_state_t * st = t_n->state;
  nodeNewConfig( st->cfg, t_n );
  load( t_n );
  return ERR_OK;
}

// A new Start value counts while nothing was kept for this configuration (the output still is the Start value).
static err_t rememberParam( node_ctx_t * t_n, const char * t_id ) {

  float kept;
  if ( 0 == strcmp( t_id, "start" ) && !rememberGet( t_n->cfgId, t_n->id, &kept ) ) {

    ( (remember_state_t *)t_n->state )->value = paramNum( t_n, "start" );
  }
  return ERR_OK;
}

static void rememberTick( node_ctx_t * t_n ) {

  remember_state_t * st = t_n->state;
  if ( nodeNewConfig( st->cfg, t_n ) ) {

    load( t_n );
  }
  outNum( t_n, OUT_OUT, st->value );
}

static void rememberPost( node_ctx_t * t_n ) {

  remember_state_t * st = t_n->state;
  float              v  = inConnected( t_n, IN_IN ) ? inNum( t_n, IN_IN ) : NAN;  // unconnected: nothing to keep
  if ( !isnan( v ) && v != st->value ) {

    st->value = v;
    nodeKept( t_n, rememberPut( t_n->cfgId, t_n->id, v ) );
  }
}

const node_type_t g_node_remember = {
  .type       = "remember",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( remember_state_t ),
  .init       = rememberInitHook,
  .tick       = rememberTick,
  .param      = rememberParam,
  .post       = rememberPost,
};
