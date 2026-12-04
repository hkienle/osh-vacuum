// src_oscillator.c – Oscillator: free-running wave between min and max (PLAN §4.5 Time), for breathing and blinking.
// The phase starts at 0 when the node starts (sine and triangle at min, square high) and survives hot swaps.
#include <math.h>

#include "nodes/nodes.h"

enum { OUT_OUT, OUT_SQUARE };
typedef enum { WAVE_SINE, WAVE_TRIANGLE, WAVE_SAW, WAVE_SQUARE } wave_t;

static const char * const kWaves[] = { "sine", "triangle", "saw", "square", NULL };
static const float        kTwoPi   = 6.28318530718f;

typedef struct {
  uint32_t startMs;
  uint8_t  wave;  // wave_t
} oscillator_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Oscillator",
  "category": "time",
  "summary": "A number that swings up and down by itself, e.g. for a breathing light.",
  "search": [ "oscillator", "blink", "blinken", "flash", "clock", "takt", "sine", "wave", "breathe", "atmen" ],
  "outputs": [
    { "id": "out", "name": "Out", "type": "num", "widget": "spark" },
    { "id": "square", "name": "Square", "type": "bool", "info": "On during the first half of each period." }
  ],
  "params": [
    { "id": "wave", "name": "Wave", "type": "enum", "default": "sine",
      "options": [ { "v": "sine", "label": "Sine" }, { "v": "triangle", "label": "Triangle" },
                   { "v": "saw", "label": "Saw" }, { "v": "square", "label": "Square" } ] },
    { "id": "period_s", "name": "Period", "type": "num", "default": 1, "min": 0.02, "max": 3600, "unit": "s" },
    { "id": "min", "name": "Minimum", "type": "num", "default": 0 },
    { "id": "max", "name": "Maximum", "type": "num", "default": 100 }
  ]
} );

static err_t oscillatorParam( node_ctx_t * t_n, const char * t_id ) {

  (void)t_id;
  oscillator_state_t * st = t_n->state;
  st->wave                = (uint8_t)nodeEnumIndex( t_n, "wave", kWaves, WAVE_SINE );
  return ERR_OK;
}

static err_t oscillatorInit( node_ctx_t * t_n ) {

  oscillator_state_t * st = t_n->state;
  st->startMs             = tickMs( t_n );
  return oscillatorParam( t_n, "wave" );
}

// Wave shape 0…1 at phase t_p ∈ [0, 1).
static float oscillatorShape( uint8_t t_wave, float t_p ) {

  switch ( t_wave ) {

    case WAVE_TRIANGLE: return t_p < 0.5f ? 2 * t_p : 2 - 2 * t_p;
    case WAVE_SAW:      return t_p;
    case WAVE_SQUARE:   return t_p < 0.5f ? 1.0f : 0.0f;
    default:            return 0.5f - 0.5f * cosf( kTwoPi * t_p );
  }
}

// The period in whole milliseconds, at least one tick. The phase is the remainder of the integer time: a float of the
// elapsed milliseconds would lose resolution after hours (steps of 256 ms after 30 days).
static uint32_t periodMs( const node_ctx_t * t_n ) {

  float ms = roundf( paramNum( t_n, "period_s" ) * 1000.0f );
  return ms >= (float)kTickMs ? ( ms < 4.0e9f ? (uint32_t)ms : 4000000000u ) : (uint32_t)kTickMs;
}

static void oscillatorTick( node_ctx_t * t_n ) {

  const oscillator_state_t * st     = t_n->state;
  uint32_t                   period = periodMs( t_n );
  float                      phase  = (float)( ( tickMs( t_n ) - st->startMs ) % period ) / (float)period;
  float                      lo     = paramNum( t_n, "min" );
  outNum( t_n, OUT_OUT, lo + oscillatorShape( st->wave, phase ) * ( paramNum( t_n, "max" ) - lo ) );
  outBool( t_n, OUT_SQUARE, phase < 0.5f );
}

const node_type_t g_node_oscillator = {
  .type       = "oscillator",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( oscillator_state_t ),
  .init       = oscillatorInit,
  .tick       = oscillatorTick,
  .param      = oscillatorParam,
};
