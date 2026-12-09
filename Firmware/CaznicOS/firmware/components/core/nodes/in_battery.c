// in_battery.c – Battery (PLAN §4.5 Inputs): readings of the on-board INA237. `percent` is the battery service's charge
// estimate (services/battery.h): from the resting voltage, held while the motor draws a high current, with the cell
// count and the empty voltage of the device settings. On USB power only, `voltage` and `percent` are invalid.
#include <math.h>

#include "nodes/nodes.h"
#include "services/battery.h"

enum { OUT_VOLTAGE, OUT_CURRENT, OUT_POWER, OUT_PERCENT, OUT_ON_BATTERY };

static const char kDescriptor[] = CZ_JSON( {
  "name": "Battery",
  "category": "input",
  "summary": "Battery voltage, motor current and an estimate of the remaining charge.",
  "search": [ "battery", "akku", "batterie", "voltage", "spannung", "charge", "ladung", "level" ],
  "info": "Measured by the current sensor on the board. The current is what the motor and the brush draw. Battery cells and Stop below come from the device settings (Safety).",
  "outputs": [
    { "id": "voltage", "name": "Voltage", "type": "num", "unit": "V", "decimals": 1, "range": [ 0, 30 ] },
    { "id": "current", "name": "Current", "type": "num", "unit": "A", "decimals": 1, "range": [ 0, 25 ], "widget": "spark" },
    { "id": "power", "name": "Power", "type": "num", "unit": "W", "decimals": 0, "range": [ 0, 600 ] },
    { "id": "percent", "name": "Charge", "type": "num", "unit": "%", "decimals": 0, "range": [ 0, 100 ], "widget": "bar",
      "info": "Estimated from the voltage at rest, the same value the app shows. It holds while the motor draws more than 2 A and for 3 s after." },
    { "id": "on_battery", "name": "On battery", "type": "bool",
      "info": "False when the board runs from USB only." }
  ],
  "resources": [ "battery" ]
} );

static void batteryTick( node_ctx_t * t_n ) {

  battery_t b;
  batteryGet( &b );
  bool bat = b.valid && b.onBattery;
  outNum( t_n, OUT_VOLTAGE, bat ? b.voltage : NAN );
  outNum( t_n, OUT_CURRENT, b.valid ? b.current : NAN );
  outNum( t_n, OUT_POWER, b.valid ? b.power : NAN );
  outNum( t_n, OUT_PERCENT, bat ? b.soc : NAN );
  if ( b.valid ) {

    outBool( t_n, OUT_ON_BATTERY, b.onBattery );
  }
  else {

    outInvalid( t_n, OUT_ON_BATTERY );
  }
}

const node_type_t g_node_battery = {
  .type       = "battery",
  .rev        = 2,
  .descriptor = kDescriptor,
  .tick       = batteryTick,
};
