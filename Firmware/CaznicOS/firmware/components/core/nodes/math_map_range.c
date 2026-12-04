// math_map_range.c – Map range: rescales [in_min, in_max] onto [out_min, out_max] (PLAN §4.5 Math).
// in_min may be greater than in_max (inverts). Curves bend the normalised position t ∈ [0, 1]; with a curve the
// position is always clamped. in_min = in_max gives an invalid result.
#include <math.h>

#include "nodes/nodes.h"

enum { IN_IN };
enum { OUT_OUT };
typedef enum { CURVE_LINEAR, CURVE_EASE, CURVE_EXPONENTIAL } map_curve_t;

static const char * const kCurves[] = { "linear", "ease", "exponential", NULL };

typedef struct {
  uint8_t curve;  // map_curve_t
} map_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Map range",
  "category": "math",
  "summary": "Rescales a number from one range to another, e.g. a distance of 180 to 30 mm to a speed of 0 to 100 %.",
  "search": [ "map", "scale", "skalieren", "convert", "umrechnen", "range", "percent", "prozent", "linear" ],
  "info": "If In min is greater than In max the direction is reversed. Ease starts and ends gently; exponential starts slowly and rises steeply.",
  "inputs": [ { "id": "in", "name": "In", "type": "num" } ],
  "outputs": [ { "id": "out", "name": "Out", "type": "num" } ],
  "params": [
    { "id": "in_min", "name": "In min", "type": "num", "default": 0 },
    { "id": "in_max", "name": "In max", "type": "num", "default": 100 },
    { "id": "out_min", "name": "Out min", "type": "num", "default": 0 },
    { "id": "out_max", "name": "Out max", "type": "num", "default": 100 },
    { "id": "clamp", "name": "Limit to the range", "type": "bool", "default": true },
    { "id": "curve", "name": "Curve", "type": "enum", "default": "linear",
      "options": [ { "v": "linear", "label": "Linear" }, { "v": "ease", "label": "Ease" },
                   { "v": "exponential", "label": "Exponential" } ] }
  ]
} );

static err_t mapInit( node_ctx_t * t_n ) {

  map_state_t * st = t_n->state;
  st->curve        = (uint8_t)nodeEnumIndex( t_n, "curve", kCurves, CURVE_LINEAR );
  return ERR_OK;
}

static err_t mapParam( node_ctx_t * t_n, const char * t_id ) {

  (void)t_id;
  return mapInit( t_n );
}

static float mapCurve( uint8_t t_curve, float t_t ) {

  switch ( t_curve ) {

    case CURVE_EASE:        return t_t * t_t * ( 3 - 2 * t_t );
    case CURVE_EXPONENTIAL: return ( expf( 4 * t_t ) - 1 ) / ( expf( 4 ) - 1 );
    default:                return t_t;
  }
}

static void mapTick( node_ctx_t * t_n ) {

  const map_state_t * st    = t_n->state;
  float               in    = inNum( t_n, IN_IN );
  float               inMin = paramNum( t_n, "in_min" ), inMax = paramNum( t_n, "in_max" );
  if ( isnan( in ) || inMin == inMax ) {

    outInvalid( t_n, OUT_OUT );
    return;
  }
  float t = ( in - inMin ) / ( inMax - inMin );
  if ( paramBool( t_n, "clamp" ) || CURVE_LINEAR != st->curve ) {

    t = nodeClamp( t, 0, 1 );
  }
  float outMin = paramNum( t_n, "out_min" );
  outNum( t_n, OUT_OUT, outMin + mapCurve( st->curve, t ) * ( paramNum( t_n, "out_max" ) - outMin ) );
}

const node_type_t g_node_map_range = {
  .type       = "map_range",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( map_state_t ),
  .init       = mapInit,
  .tick       = mapTick,
  .param      = mapParam,
};
