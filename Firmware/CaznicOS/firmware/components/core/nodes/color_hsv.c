// color_hsv.c – HSV color: hue (°), saturation and value (%) to RGB (PLAN §4.5 Color & Text). Hue wraps around 360,
// saturation and value are clamped to 0…100; any invalid input gives an invalid color.
#include <math.h>

#include "nodes/nodes.h"

enum { IN_HUE, IN_SATURATION, IN_VALUE };
enum { OUT_COLOR };

static const char kDescriptor[] = CZ_JSON( {
  "name": "HSV color",
  "category": "color_text",
  "summary": "Makes a color from hue, saturation and brightness.",
  "search": [ "hsv", "hue", "farbton", "rainbow", "regenbogen", "color wheel", "farbe" ],
  "inputs": [
    { "id": "hue", "name": "Hue", "type": "num", "unit": "°", "range": [ 0, 360 ], "default": 0 },
    { "id": "saturation", "name": "Saturation", "type": "num", "unit": "%", "range": [ 0, 100 ], "default": 100 },
    { "id": "value", "name": "Brightness", "type": "num", "unit": "%", "range": [ 0, 100 ], "default": 100 }
  ],
  "outputs": [ { "id": "color", "name": "Color", "type": "color", "widget": "color" } ]
} );

static uint32_t hsvToRgb( float t_h, float t_s, float t_v ) {

  float h = fmodf( t_h, 360.0f );
  h       = h < 0 ? h + 360.0f : h;
  float c = t_v * t_s, x = c * ( 1 - fabsf( fmodf( h / 60.0f, 2 ) - 1 ) ), m = t_v - c;
  float rgb[6][3] = { { c, x, 0 }, { x, c, 0 }, { 0, c, x }, { 0, x, c }, { x, 0, c }, { c, 0, x } };
  int   sector    = (int)( h / 60.0f ) % 6;
  uint32_t out    = 0;
  for ( int k = 0; k < 3; ++k ) {

    out = ( out << 8 ) | (uint32_t)lroundf( ( rgb[sector][k] + m ) * 255.0f );
  }
  return out;
}

static void hsvTick( node_ctx_t * t_n ) {

  float h = inNum( t_n, IN_HUE ), s = inNum( t_n, IN_SATURATION ), v = inNum( t_n, IN_VALUE );
  if ( isnan( h ) || isnan( s ) || isnan( v ) ) {

    outInvalid( t_n, OUT_COLOR );
    return;
  }
  outColor( t_n, OUT_COLOR, hsvToRgb( h, nodeClamp( s, 0, 100 ) / 100.0f, nodeClamp( v, 0, 100 ) / 100.0f ) );
}

const node_type_t g_node_hsv = {
  .type       = "hsv",
  .rev        = 1,
  .descriptor = kDescriptor,
  .tick       = hsvTick,
};
