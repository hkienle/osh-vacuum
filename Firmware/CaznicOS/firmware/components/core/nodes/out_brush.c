// out_brush.c – Brush (PLAN §4.5 Outputs): BRUSH_EN on J22, on/off only (the hardware switch is slow, no PWM).
// Invalid `on` counts as off. Follows safety like the motor, including the preview inhibit (`disarmed`).
#include "nodes/nodes.h"
#include "services/brush.h"
#include "services/safety.h"

enum { IN_ON };

static const char kDescriptor[] = CZ_JSON( {
  "name": "Brush",
  "category": "output",
  "summary": "Switches the brush motor on J22 on and off.",
  "search": [ "brush", "bürste", "roller", "walze", "motor" ],
  "inputs": [ { "id": "on", "name": "On", "type": "bool", "default": false } ],
  "resources": [ "brush" ]
} );

static err_t brushInitNode( node_ctx_t * t_n ) {

  (void)t_n;
  return brushClaim();
}

static void brushDeinit( node_ctx_t * t_n ) {

  (void)t_n;
  brushRelease();
}

static void brushTick( node_ctx_t * t_n ) {

  brushRequest( inValid( t_n, IN_ON ) && inBool( t_n, IN_ON ) );
  bool disarmed = safetyInhibited();
  if ( disarmed != ( NODE_DISARMED == t_n->status ) ) {

    nodeSetState( t_n, disarmed ? NODE_DISARMED : NODE_OK, NULL );
  }
}

const node_type_t g_node_brush = {
  .type       = "brush",
  .rev        = 1,
  .descriptor = kDescriptor,
  .init       = brushInitNode,
  .tick       = brushTick,
  .deinit     = brushDeinit,
};
