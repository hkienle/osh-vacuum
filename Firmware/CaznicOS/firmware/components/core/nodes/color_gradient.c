// color_gradient.c – Gradient: a color between two or three stops for t = 0…100 % (PLAN §4.5 Color & Text).
// Interpolates in RGB; t outside 0…100 is clamped; invalid t gives an invalid color.
#include <math.h>

#include "nodes/nodes.h"

enum { IN_T };
enum { OUT_COLOR };

static const char kDescriptor[] = CZ_JSON( {
  "name": "Gradient",
  "category": "color_text",
  "summary": "Picks a color along a gradient, e.g. green at 0 % to red at 100 %.",
  "search": [ "gradient", "verlauf", "farbverlauf", "color scale", "heat", "map color" ],
  "inputs": [ { "id": "t", "name": "Position", "type": "num", "unit": "%", "range": [ 0, 100 ] } ],
  "outputs": [ { "id": "color", "name": "Color", "type": "color", "widget": "color" } ],
  "params": [
    { "id": "from", "name": "Color at 0 %", "type": "color", "default": "#00C853" },
    { "id": "use_mid", "name": "Middle color", "type": "bool", "default": false },
    { "id": "mid", "name": "Color at 50 %", "type": "color", "default": "#FFC400", "show_if": { "param": "use_mid", "is": true } },
    { "id": "to", "name": "Color at 100 %", "type": "color", "default": "#FF1744" }
  ]
} );

static uint32_t gradientMix( uint32_t t_a, uint32_t t_b, float t_u ) {

  uint32_t out = 0;
  for ( int shift = 0; shift <= 16; shift += 8 ) {

    float a = (float)( ( t_a >> shift ) & 0xFF ), b = (float)( ( t_b >> shift ) & 0xFF );
    out |= (uint32_t)lroundf( a + ( b - a ) * t_u ) << shift;
  }
  return out;
}

static void gradientTick( node_ctx_t * t_n ) {

  float t = inNum( t_n, IN_T );
  if ( isnan( t ) ) {

    outInvalid( t_n, OUT_COLOR );
    return;
  }
  float u = nodeClamp( t, 0, 100 ) / 100.0f;
  if ( !paramBool( t_n, "use_mid" ) ) {

    outColor( t_n, OUT_COLOR, gradientMix( paramColor( t_n, "from" ), paramColor( t_n, "to" ), u ) );
  }
  else if ( u < 0.5f ) {

    outColor( t_n, OUT_COLOR, gradientMix( paramColor( t_n, "from" ), paramColor( t_n, "mid" ), u * 2 ) );
  }
  else {

    outColor( t_n, OUT_COLOR, gradientMix( paramColor( t_n, "mid" ), paramColor( t_n, "to" ), u * 2 - 1 ) );
  }
}

const node_type_t g_node_gradient = {
  .type       = "gradient",
  .rev        = 1,
  .descriptor = kDescriptor,
  .tick       = gradientTick,
};
