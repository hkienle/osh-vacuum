// in_ntc.c – Temperature probe (PLAN §4.5 Inputs): the external NTC on J53. Invalid when nothing is connected or the
// probe is shorted. The probe model (R25, beta) is handed to the ntc service, which safety reads as well.
#include <math.h>

#include "nodes/nodes.h"
#include "services/ntc.h"

enum { OUT_TEMPERATURE };

static const char kDescriptor[] = CZ_JSON( {
  "name": "Temperature probe",
  "category": "input",
  "summary": "Temperature from an NTC probe plugged into J53, e.g. on the motor.",
  "search": [ "temperature", "temperatur", "ntc", "probe", "fühler", "overheat", "hitze" ],
  "info": "Invalid when no probe is connected. The over-temperature protection uses the same reading.",
  "outputs": [
    { "id": "temperature", "name": "Temperature", "type": "num", "unit": "°C", "decimals": 1, "range": [ 0, 100 ],
      "widget": "thermo" }
  ],
  "params": [
    { "id": "r25_ohm", "name": "Resistance at 25 °C", "type": "num", "hardware": true, "default": 10000, "min": 1000, "max": 100000,
      "step": 100, "expert": true, "info": "Ohms, from the probe's data sheet." },
    { "id": "beta", "name": "Beta value", "type": "num", "hardware": true, "default": 3950, "min": 2000, "max": 6000, "step": 1,
      "expert": true, "info": "Kelvin, from the probe's data sheet (B25/85 or B25/50)." }
  ],
  "resources": [ "ntc" ]
} );

static err_t ntcInitNode( node_ctx_t * t_n ) {

  ntcSetModel( paramNum( t_n, "r25_ohm" ), paramNum( t_n, "beta" ) );
  return ERR_OK;
}

static err_t ntcParam( node_ctx_t * t_n, const char * t_id ) {

  (void)t_id;
  return ntcInitNode( t_n );
}

static void ntcDeinit( node_ctx_t * t_n ) {

  (void)t_n;
  ntcSetModel( 10000.0f, 3950.0f );  // safety keeps using the default model
}

static void ntcTick( node_ctx_t * t_n ) {

  float c;
  outNum( t_n, OUT_TEMPERATURE, ntcTempC( &c ) ? c : NAN );
}

const node_type_t g_node_ntc = {
  .type       = "ntc",
  .rev        = 1,
  .descriptor = kDescriptor,
  .init       = ntcInitNode,
  .tick       = ntcTick,
  .param      = ntcParam,
  .deinit     = ntcDeinit,
};
