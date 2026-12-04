// src_start.c – Start (proposal §4.2): one pulse in the first tick after the device started and after another
// configuration started, e.g. to set a counter. Edits of the running configuration (a preview, Apply) give none.
#include "nodes/nodes.h"

enum { OUT_START };

typedef struct {
  char cfg[kCfgIdMax + 1];  // the configuration the pulse was for
} start_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Start",
  "category": "constant",
  "summary": "One pulse right after switching on and after a configuration loads, e.g. to set something up.",
  "search": [ "start", "boot", "begin", "init", "einschalten", "power on", "reset", "once" ],
  "outputs": [ { "id": "start", "name": "Start", "type": "bool", "pulse": true } ]
} );

static void startTick( node_ctx_t * t_n ) {

  start_state_t * st = t_n->state;
  outBool( t_n, OUT_START, nodeNewConfig( st->cfg, t_n ) );
}

const node_type_t g_node_start = {
  .type       = "start",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( start_state_t ),
  .tick       = startTick,
};
