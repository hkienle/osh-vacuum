// motor_pwm.c – Motor protocol `pwm`: duty-cycle PWM on IO17 (LEDC). Idle is duty 0 (100 % when inverted); a running
// level maps linearly to duty_min … duty_max. Proven on the board in the V2 test suite.
#include "hal/hal.h"
#include "services/motor_proto.h"

static const motor_cfg_t * m_cfg;

static float duty01( float t_level ) {

  float duty = t_level > 0 ? ( m_cfg->dutyMin + t_level / 100.0f * ( m_cfg->dutyMax - m_cfg->dutyMin ) ) / 100.0f : 0;
  duty       = duty < 0 ? 0 : duty > 1 ? 1 : duty;
  return m_cfg->invert ? 1.0f - duty : duty;
}

static void pwmSet( float t_level ) { halMotorPwm( m_cfg->freqHz, duty01( t_level ) ); }

static void pwmIdle( void ) { pwmSet( 0 ); }

static bool pwmStart( const motor_cfg_t * t_cfg ) {

  m_cfg = t_cfg;
  halMotorSigMode( MOTSIG_PWM );
  pwmIdle();
  return true;
}

static void pwmStop( void ) { halMotorSigMode( MOTSIG_OFF ); }

const motor_proto_t g_motorPwm = {
  .id        = "pwm",
  .available = true,
  .start     = pwmStart,
  .set       = pwmSet,
  .idle      = pwmIdle,
  .stop      = pwmStop,
  .armMs     = 0,
};
