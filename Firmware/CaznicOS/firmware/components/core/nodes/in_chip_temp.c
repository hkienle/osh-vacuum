// in_chip_temp.c – Board temperature (PLAN §4.5 Inputs): the ESP32's internal sensor, sampled once a second.
#include <math.h>

#include "nodes/nodes.h"
#include "services/ntc.h"

enum { OUT_TEMPERATURE };

static const char kDescriptor[] = CZ_JSON( {
  "name": "Board temperature",
  "category": "input",
  "summary": "Temperature of the processor on the board.",
  "search": [ "temperature", "temperatur", "chip", "board", "overheat", "hitze" ],
  "info": "Reads a few degrees above the air around the board. Above 95 °C the motor stops for protection.",
  "outputs": [
    { "id": "temperature", "name": "Temperature", "type": "num", "unit": "°C", "decimals": 0, "range": [ 0, 100 ],
      "widget": "thermo" }
  ]
} );

static void chipTick( node_ctx_t * t_n ) {

  float c;
  outNum( t_n, OUT_TEMPERATURE, ntcChipC( &c ) ? c : NAN );
}

const node_type_t g_node_chip_temp = {
  .type       = "chip_temp",
  .rev        = 1,
  .descriptor = kDescriptor,
  .tick       = chipTick,
};
