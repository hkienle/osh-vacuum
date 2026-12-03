// in_device.c – Device status (PLAN §4.5 Inputs): whether a protection is active, whether an app is connected, and
// the time since start. Uptime comes from the tick counter (10 ms steps), like all time inside the graph.
#include "graph/runtime.h"
#include "nodes/nodes.h"
#include "services/safety.h"

enum { OUT_FAULT, OUT_LINKED, OUT_UPTIME };

static const char kDescriptor[] = CZ_JSON( {
  "name": "Device status",
  "category": "input",
  "summary": "Protection state, app connection and time since start.",
  "outputs": [
    { "id": "fault", "name": "Fault", "type": "bool", "info": "True while a protection keeps the motor off." },
    { "id": "linked", "name": "App connected", "type": "bool" },
    { "id": "uptime", "name": "Uptime", "type": "num", "unit": "s", "decimals": 0 }
  ]
} );

static void deviceTick( node_ctx_t * t_n ) {

  outBool( t_n, OUT_FAULT, 0 != safetyFaults() );
  outBool( t_n, OUT_LINKED, safetyLinked() );
  outNum( t_n, OUT_UPTIME, (float)( runtimeTicks() / ( 1000u / kTickMs ) ) );
}

const node_type_t g_node_device = {
  .type       = "device",
  .rev        = 1,
  .descriptor = kDescriptor,
  .tick       = deviceTick,
};
