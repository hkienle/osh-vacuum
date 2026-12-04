// math_pid.c – PID (proposal §4.2, Expert): drives the output so the measurement follows the setpoint, e.g. a constant
// motor speed from the tacho. Derivative on the measurement (no kick when the setpoint jumps), the integral stops
// growing while the output is at a limit (anti-windup). Enable off, or an invalid setpoint or measurement, gives
// "Output when off" and clears the integral.
#include <math.h>

#include "nodes/nodes.h"

enum { IN_SET, IN_MEAS, IN_ENABLE };
enum { OUT_OUT, OUT_ERROR };

typedef struct {
  bool  known;     // lastMeas holds a measurement
  float integral;  // in output units
  float lastMeas;
} pid_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "PID",
  "category": "math",
  "expert": true,
  "summary": "Drives an output so a measurement follows a setpoint, e.g. a constant motor speed.",
  "info": "Output = Kp · error + Ki · ∫error dt − Kd · d(measurement)/dt, limited to Min…Max, with error = setpoint − measurement. Reverse inverts the controller's action (all three terms change sign). The Error output is always setpoint − measurement.",
  "search": [ "pid", "regler", "controller", "control loop", "regelung", "closed loop", "feedback", "setpoint", "sollwert" ],
  "inputs": [
    { "id": "setpoint", "name": "Setpoint", "type": "num", "param": "setpoint" },
    { "id": "measured", "name": "Measured", "type": "num" },
    { "id": "enable", "name": "Enable", "type": "bool", "default": true }
  ],
  "outputs": [
    { "id": "out", "name": "Output", "type": "num" },
    { "id": "error", "name": "Error", "type": "num" }
  ],
  "params": [
    { "id": "setpoint", "name": "Setpoint", "type": "num", "default": 0 },
    { "id": "kp", "name": "Kp", "type": "num", "default": 1, "min": 0 },
    { "id": "ki", "name": "Ki", "type": "num", "default": 0, "min": 0, "unit": "1/s" },
    { "id": "kd", "name": "Kd", "type": "num", "default": 0, "min": 0, "unit": "s" },
    { "id": "out_min", "name": "Min", "type": "num", "default": 0 },
    { "id": "out_max", "name": "Max", "type": "num", "default": 100 },
    { "id": "off_value", "name": "Output when off", "type": "num", "default": 0 },
    { "id": "reverse", "name": "Reverse", "type": "bool", "default": false, "info": "For outputs that lower the measurement when they rise (cooling)." }
  ]
} );

// Anti-windup: the integral after one step from t_now to t_next, where t_lo and t_hi are the integrals that put the
// output exactly on Min and Max. It grows only until the output reaches Max and shrinks only until it reaches Min, so
// the output gets to the limit and the integral stops there. An integral already past a limit (Min or Max changed while
// running) is not pulled back; it can only move towards the range.
static float limitIntegral( float t_now, float t_next, float t_lo, float t_hi ) {

  if ( t_next > t_now ) {

    float top = t_hi > t_now ? t_hi : t_now;
    return t_next < top ? t_next : top;
  }
  float bottom = t_lo < t_now ? t_lo : t_now;
  return t_next > bottom ? t_next : bottom;
}

static void pidTick( node_ctx_t * t_n ) {

  pid_state_t * st   = t_n->state;
  float         sp   = inNum( t_n, IN_SET );
  float         meas = inNum( t_n, IN_MEAS );
  if ( !inBool( t_n, IN_ENABLE ) || isnan( sp ) || isnan( meas ) ) {

    st->integral = 0;
    st->known    = false;
    outNum( t_n, OUT_OUT, paramNum( t_n, "off_value" ) );
    if ( isnan( sp ) || isnan( meas ) ) {

      outInvalid( t_n, OUT_ERROR );
    } else {

      outNum( t_n, OUT_ERROR, sp - meas );
    }
    return;
  }
  const float dt   = kTickMs / 1000.0f;
  float       sign = paramBool( t_n, "reverse" ) ? -1.0f : 1.0f;
  float       err  = sign * ( sp - meas );
  float       lo   = paramNum( t_n, "out_min" );
  float       hi   = paramNum( t_n, "out_max" );
  if ( lo > hi ) {

    float t = lo;
    lo      = hi;
    hi      = t;
  }
  float deriv = st->known ? -sign * ( meas - st->lastMeas ) / dt : 0;
  float p     = paramNum( t_n, "kp" ) * err;
  float d     = paramNum( t_n, "kd" ) * deriv;
  float next  = st->integral + paramNum( t_n, "ki" ) * err * dt;
  st->integral = limitIntegral( st->integral, next, lo - p - d, hi - p - d );
  st->lastMeas = meas;
  st->known    = true;
  outNum( t_n, OUT_OUT, nodeClamp( p + st->integral + d, lo, hi ) );
  outNum( t_n, OUT_ERROR, sp - meas );
}

const node_type_t g_node_pid = {
  .type       = "pid",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( pid_state_t ),
  .tick       = pidTick,
};
