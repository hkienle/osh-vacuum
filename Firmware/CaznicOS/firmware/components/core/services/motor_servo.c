// motor_servo.c – Motor protocol `servo`: RC ESC pulses (LEDC at rate_hz). Idle and 0 % are pulse_min_us, 100 % is
// pulse_max_us. ESCs arm after seeing the minimum pulse for a while, hence armMs 1500.
#include "hal/hal.h"
#include "services/motor_proto.h"

static const motor_cfg_t * m_cfg;

static void servoSet( float t_level ) {

  float level = t_level < 0 ? 0 : t_level > 100 ? 100 : t_level;
  float us    = m_cfg->pulseMinUs + level / 100.0f * ( m_cfg->pulseMaxUs - m_cfg->pulseMinUs );
  halMotorPwm( m_cfg->rateHz, us * m_cfg->rateHz / 1e6f );
}

static void servoIdle( void ) { servoSet( 0 ); }

static bool servoStart( const motor_cfg_t * t_cfg ) {

  m_cfg = t_cfg;
  halMotorSigMode( MOTSIG_PWM );
  servoIdle();
  return true;
}

static void servoStop( void ) { halMotorSigMode( MOTSIG_OFF ); }

const motor_proto_t g_motorServo = {
  .id        = "servo",
  .available = true,
  .start     = servoStart,
  .set       = servoSet,
  .idle      = servoIdle,
  .stop      = servoStop,
  .armMs     = 1500,
};
