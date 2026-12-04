// out_status_led.c – Status LED (PLAN §4.5 Outputs): takes the STAT LED from the system blink codes while it exists.
#include "nodes/nodes.h"
#include "services/statled.h"

enum { IN_ON };

static const char kDescriptor[] = CZ_JSON( {
  "name": "Status LED",
  "category": "output",
  "summary": "The small STAT LED on the board.",
  "search": [ "status", "led", "indicator", "anzeige", "light" ],
  "info": "Without this module the LED shows the system state: on = running, slow blink = safe mode, two short blinks = fault.",
  "inputs": [ { "id": "on", "name": "On", "type": "bool", "default": false } ],
  "params": [
    { "id": "blink_hz", "name": "Blink rate", "type": "num", "default": 0, "min": 0, "max": 10, "step": 0.5, "unit": "Hz",
      "info": "0 = steady light while On." }
  ],
  "resources": [ "statled" ]
} );

static err_t statInit( node_ctx_t * t_n ) {

  (void)t_n;
  return statledClaim();
}

static void statDeinit( node_ctx_t * t_n ) {

  (void)t_n;
  statledRelease();
}

static void statTick( node_ctx_t * t_n ) {

  statledSet( inValid( t_n, IN_ON ) && inBool( t_n, IN_ON ), paramNum( t_n, "blink_hz" ) );
}

const node_type_t g_node_status_led = {
  .type       = "status_led",
  .rev        = 1,
  .descriptor = kDescriptor,
  .init       = statInit,
  .tick       = statTick,
  .deinit     = statDeinit,
};
