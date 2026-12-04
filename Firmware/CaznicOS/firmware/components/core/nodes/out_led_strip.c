// out_led_strip.c – LED strip (PLAN §4.5 Outputs): drives pixels first … first + count − 1 of the strip on J60.
// `bar` fills `level` of the range (last pixel dimmed proportionally), `solid` lights all pixels scaled by `level`,
// `dot` lights one pixel at `level`. Invalid inputs or `on` false turn this node's pixels off.
#include <math.h>

#include "nodes/nodes.h"
#include "services/leds.h"

enum { IN_LEVEL, IN_COLOR, IN_ON };
enum { EFFECT_BAR, EFFECT_SOLID, EFFECT_DOT };

static const char kDescriptor[] = CZ_JSON( {
  "name": "LED strip",
  "category": "output",
  "summary": "Shows a level or a color on WS2812 LEDs connected to J60.",
  "search": [ "led", "light", "licht", "strip", "ring", "color", "farbe", "lamp", "rgb", "neopixel" ],
  "info": "Several LED strip modules can share one strip if their pixel ranges do not overlap. The strip current is limited to 1 A.",
  "inputs": [
    { "id": "level", "name": "Level", "type": "num", "unit": "%", "range": [ 0, 100 ], "default": 100 },
    { "id": "color", "name": "Color", "type": "color", "param": "color" },
    { "id": "on", "name": "On", "type": "bool", "default": true }
  ],
  "params": [
    { "id": "first", "name": "First LED", "type": "num", "default": 0, "min": 0, "max": 255, "step": 1, "rebuild": true,
      "info": "Position of this module's first pixel on the strip, counting from 0." },
    { "id": "count", "name": "Number of LEDs", "type": "num", "hardware": true, "default": 10, "min": 1, "max": 256, "step": 1,
      "rebuild": true },
    { "id": "effect", "name": "Effect", "type": "enum", "default": "bar",
      "options": [ { "v": "bar", "label": "Bar" }, { "v": "solid", "label": "Solid" }, { "v": "dot", "label": "Dot" } ] },
    { "id": "color", "name": "Color", "type": "color", "default": "#FF5A00" },
    { "id": "background", "name": "Background", "type": "color", "default": "#000000", "expert": true,
      "info": "Color of the pixels the bar or dot does not light." },
    { "id": "brightness", "name": "Brightness", "type": "num", "default": 30, "min": 0, "max": 100, "step": 1,
      "unit": "%", "setting": true },
    { "id": "reverse", "name": "Reverse direction", "type": "bool", "default": false }
  ],
  "resources": [ "led:{first}+{count}" ]
} );

static const char * const kEffects[] = { "bar", "solid", "dot", NULL };

// t_rgb with every channel multiplied by t_k (0…1).
static uint32_t scale( uint32_t t_rgb, float t_k ) {

  uint32_t out = 0;
  for ( int shift = 0; shift <= 16; shift += 8 ) {

    out |= (uint32_t)lroundf( (float)( t_rgb >> shift & 0xFF ) * t_k ) << shift;
  }
  return out;
}

// Color of pixel t_i (0-based inside the range, before brightness) for the current effect.
static uint32_t pixel( int t_effect, uint16_t t_i, uint16_t t_count, float t_level, uint32_t t_fg, uint32_t t_bg ) {

  float frac = t_level / 100.0f;
  if ( EFFECT_SOLID == t_effect ) {

    return scale( t_fg, frac );
  }
  if ( EFFECT_DOT == t_effect ) {

    return t_i == (uint16_t)lroundf( frac * (float)( t_count - 1 ) ) ? t_fg : t_bg;
  }
  float lit = frac * (float)t_count - (float)t_i;  // > 1: fully lit, 0…1: partly, < 0: off
  return lit >= 1.0f ? t_fg : lit > 0 ? scale( t_fg, lit ) : t_bg;
}

static err_t stripInit( node_ctx_t * t_n ) {

  return ledsClaim( (uint16_t)paramNum( t_n, "first" ), (uint16_t)paramNum( t_n, "count" ) );
}

static void stripDeinit( node_ctx_t * t_n ) {

  ledsRelease( (uint16_t)paramNum( t_n, "first" ), (uint16_t)paramNum( t_n, "count" ) );
}

static void stripTick( node_ctx_t * t_n ) {

  uint16_t first  = (uint16_t)paramNum( t_n, "first" );
  uint16_t count  = (uint16_t)paramNum( t_n, "count" );
  bool     on     = inValid( t_n, IN_LEVEL ) && inValid( t_n, IN_COLOR ) && inValid( t_n, IN_ON ) && inBool( t_n, IN_ON );
  float    level  = nodeClamp( inNum( t_n, IN_LEVEL ), 0, 100 );
  float    bright = paramNum( t_n, "brightness" ) / 100.0f;
  int      effect = nodeEnumIndex( t_n, "effect", kEffects, EFFECT_BAR );
  uint32_t fg     = inColor( t_n, IN_COLOR );
  uint32_t bg     = paramColor( t_n, "background" );
  bool     rev    = paramBool( t_n, "reverse" );
  for ( uint16_t i = 0; i < count; ++i ) {

    uint32_t rgb = on ? scale( pixel( effect, i, count, level, fg, bg ), bright ) : 0;
    ledsSet( (uint16_t)( first + ( rev ? count - 1 - i : i ) ), rgb );
  }
}

const node_type_t g_node_led_strip = {
  .type       = "led_strip",
  .rev        = 1,
  .descriptor = kDescriptor,
  .init       = stripInit,
  .tick       = stripTick,
  .deinit     = stripDeinit,
};
