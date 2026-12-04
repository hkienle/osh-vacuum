// in_battery.c – Battery (PLAN §4.5 Inputs): readings of the on-board INA237. `percent` is a resting-voltage estimate
// per cell between `cell_empty_v` and `cell_full_v`, low-pass filtered over 5 s and frozen while more than 2 A flow
// (the voltage sags under load). On USB power only, `voltage` and `percent` are invalid.
#include <math.h>

#include "nodes/nodes.h"
#include "services/battery.h"

enum { OUT_VOLTAGE, OUT_CURRENT, OUT_POWER, OUT_PERCENT, OUT_ON_BATTERY };

static const float kPercentTauMs = 5000.0f;
static const float kFreezeAboveA = 2.0f;

typedef struct {
  float percent;
  bool  hasPercent;
} battery_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Battery",
  "category": "input",
  "summary": "Battery voltage, motor current and an estimate of the remaining charge.",
  "search": [ "battery", "akku", "batterie", "voltage", "spannung", "charge", "ladung", "level" ],
  "info": "Measured by the current sensor on the board. The current is what the motor and the brush draw.",
  "outputs": [
    { "id": "voltage", "name": "Voltage", "type": "num", "unit": "V", "decimals": 1, "range": [ 0, 30 ] },
    { "id": "current", "name": "Current", "type": "num", "unit": "A", "decimals": 1, "range": [ 0, 25 ], "widget": "spark" },
    { "id": "power", "name": "Power", "type": "num", "unit": "W", "decimals": 0, "range": [ 0, 600 ] },
    { "id": "percent", "name": "Charge", "type": "num", "unit": "%", "decimals": 0, "range": [ 0, 100 ], "widget": "bar",
      "info": "Estimated from the voltage at rest; it does not change while the motor draws a high current." },
    { "id": "on_battery", "name": "On battery", "type": "bool",
      "info": "False when the board runs from USB only." }
  ],
  "params": [
    { "id": "cells", "name": "Cells", "type": "enum", "hardware": true, "default": "auto",
      "options": [ { "v": "auto", "label": "Detect" }, { "v": 3, "label": "3S" }, { "v": 4, "label": "4S" },
                   { "v": 5, "label": "5S" }, { "v": 6, "label": "6S" }, { "v": 7, "label": "7S" } ],
      "info": "Number of cells in series. Detect reads it from the voltage at start-up." },
    { "id": "cell_empty_v", "name": "Empty cell", "type": "num", "hardware": true, "default": 3.3, "min": 2.5, "max": 4.0, "step": 0.05,
      "unit": "V", "expert": true },
    { "id": "cell_full_v", "name": "Full cell", "type": "num", "hardware": true, "default": 4.2, "min": 3.5, "max": 4.4, "step": 0.05,
      "unit": "V", "expert": true }
  ],
  "resources": [ "battery" ]
} );

static float rawPercent( const node_ctx_t * t_n, const battery_t * t_b ) {

  uint8_t cells = paramIs( t_n, "cells", "auto" ) ? t_b->cells : (uint8_t)paramNum( t_n, "cells" );
  float   empty = paramNum( t_n, "cell_empty_v" );
  float   full  = paramNum( t_n, "cell_full_v" );
  if ( !cells || full <= empty ) {

    return NAN;
  }
  return nodeClamp( ( t_b->voltage / cells - empty ) / ( full - empty ) * 100.0f, 0, 100 );
}

static void updatePercent( node_ctx_t * t_n, battery_state_t * t_st, const battery_t * t_b ) {

  float raw = t_b->valid && t_b->onBattery ? rawPercent( t_n, t_b ) : NAN;
  if ( isnan( raw ) ) {

    t_st->hasPercent = false;
  }
  else if ( !t_st->hasPercent ) {

    t_st->percent    = raw;
    t_st->hasPercent = true;
  }
  else if ( t_b->current <= kFreezeAboveA ) {

    t_st->percent += ( raw - t_st->percent ) * (float)kTickMs / kPercentTauMs;
  }
  outNum( t_n, OUT_PERCENT, t_st->hasPercent ? t_st->percent : NAN );
}

static void batteryTick( node_ctx_t * t_n ) {

  battery_t b;
  batteryGet( &b );
  bool bat = b.valid && b.onBattery;
  outNum( t_n, OUT_VOLTAGE, bat ? b.voltage : NAN );
  outNum( t_n, OUT_CURRENT, b.valid ? b.current : NAN );
  outNum( t_n, OUT_POWER, b.valid ? b.power : NAN );
  if ( b.valid ) {

    outBool( t_n, OUT_ON_BATTERY, b.onBattery );
  }
  else {

    outInvalid( t_n, OUT_ON_BATTERY );
  }
  updatePercent( t_n, t_n->state, &b );
}

const node_type_t g_node_battery = {
  .type       = "battery",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( battery_state_t ),
  .tick       = batteryTick,
};
