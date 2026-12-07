// pid.c – The code logic example of the SDK: a PID controller, written to be read next to the built-in PID block
// (firmware/components/core/nodes/math_pid.c). The same behaviour: derivative on the measurement (no kick when the
// setpoint jumps), an integral that stops growing while the output sits at a limit (anti-windup), output limited to
// Min…Max, Reverse for outputs that lower the measurement. Enable off, or an invalid setpoint or measurement, gives
// "Output when off" and clears the integral. The differences: dt comes from the clock instead of the fixed graph tick,
// because polls of code blocks come late by the jitter of the drvvm task; and the setpoint is an input only, since a
// package input cannot fall back to a parameter (wire a Number block for a fixed one).
#include <stdbool.h>
#include <stdint.h>

#include "caznic_driver.h"
#include "cz_ports.h"

// No fused multiply-add, so native builds round exactly like wasm and the test vectors give the same on both.
#pragma STDC FP_CONTRACT OFF

// Bounds of dt. A poll that comes early still counts as half a period, so noise is not divided by almost no time.
// After a gap longer than kGapUs (other code blocks used up their budgets) the last measurement says nothing about the
// slope, and the poll starts again like the first one.
enum { kDtMinUs = CZ_PERIOD_MS * 500, kGapUs = 500000 };

static bool     s_known;     // s_lastMeas and s_lastUs hold the previous poll
static float    s_integral;  // in output units
static float    s_lastMeas;
static uint64_t s_lastUs;

static float clamp( float t_v, float t_lo, float t_hi ) { return t_v < t_lo ? t_lo : t_v > t_hi ? t_hi : t_v; }

// Anti-windup: the integral after one step from t_now to t_next, where t_lo and t_hi are the integrals that would put
// the output exactly on Min and Max. It grows only until the output reaches Max and shrinks only until it reaches Min,
// so the output gets to the limit and the integral stops there (the built-in block skips a step that would cross the
// limit, so its output can stop just short of it). An integral already past a limit (Min or Max changed while
// running) is not pulled back; it can only move towards the range.
static float limitIntegral( float t_now, float t_next, float t_lo, float t_hi ) {

  if ( t_next > t_now ) {

    float top = t_hi > t_now ? t_hi : t_now;
    return t_next < top ? t_next : top;
  }
  float bottom = t_lo < t_now ? t_lo : t_now;
  return t_next > bottom ? t_next : bottom;
}

int drv_init( void ) {

  // A native build keeps its statics across starts, so every start sets them.
  s_known    = false;
  s_integral = 0;
  s_lastMeas = 0;
  s_lastUs   = 0;
  return CZ_OK;
}

// The gains, the limits and "Output when off" are live: a change runs drv_write instead of drv_init, so the integral
// and the time base stay. drv_poll reads the parameters at every poll, so there is nothing left to do here; the
// manifest's write.min_ms keeps the host from running it at every change of the measurement too. Reverse is not
// live: the integral was built up with the other sign, so a change starts the block again.
int drv_write( void ) {

  return CZ_OK;
}

int drv_poll( void ) {

  float sp     = cz_in( CZ_IN_SETPOINT );
  float meas   = cz_in( CZ_IN_MEASURED );
  bool  spOk   = cz_in_valid( CZ_IN_SETPOINT );  // an invalid input still gives a number: its last valid value
  bool  measOk = cz_in_valid( CZ_IN_MEASURED );
  bool  on     = cz_in_valid( CZ_IN_ENABLE ) && cz_in_bool( CZ_IN_ENABLE );
  if ( !on || !spOk || !measOk ) {

    s_integral = 0;
    s_known    = false;  // the next poll that runs starts like the first one
    cz_out( CZ_OUT_OUT, cz_param( CZ_PARAM_OFF_VALUE ) );
    if ( spOk && measOk ) {

      cz_out( CZ_OUT_ERROR, sp - meas );
    }
    else {

      cz_out_invalid( CZ_OUT_ERROR );
    }
    return CZ_OK;
  }
  float sign = 0.0f != cz_param( CZ_PARAM_REVERSE ) ? -1.0f : 1.0f;
  float err  = sign * ( sp - meas );
  float lo   = cz_param( CZ_PARAM_OUT_MIN );
  float hi   = cz_param( CZ_PARAM_OUT_MAX );
  if ( lo > hi ) {

    float t = lo;
    lo      = hi;
    hi      = t;
  }
  float    p   = cz_param( CZ_PARAM_KP ) * err;
  float    d   = 0;
  uint64_t now = cz_micros();
  uint64_t us  = now - s_lastUs;
  // The first poll after a start has no previous measurement and no time step: P only.
  if ( s_known && us <= kGapUs ) {

    float dt   = (float)( us < kDtMinUs ? kDtMinUs : us ) / 1e6f;
    d          = -sign * cz_param( CZ_PARAM_KD ) * ( meas - s_lastMeas ) / dt;
    s_integral = limitIntegral( s_integral, s_integral + cz_param( CZ_PARAM_KI ) * err * dt, lo - p - d, hi - p - d );
  }
  s_known    = true;
  s_lastMeas = meas;
  s_lastUs   = now;
  cz_out( CZ_OUT_OUT, clamp( p + s_integral + d, lo, hi ) );
  cz_out( CZ_OUT_ERROR, sp - meas );
  return CZ_OK;
}
