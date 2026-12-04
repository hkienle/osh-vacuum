// motor_proto.h – Interface of a motor signal protocol on J61 (PLAN §3.10). Adding a protocol = one file implementing
// motor_proto_t + one entry in motor.c's protocol table + an option of the motor node's `protocol` parameter.
#pragma once

#include <stdbool.h>
#include <stdint.h>

// Motor configuration, from the motor node's parameters. Levels are percent (0–100).
typedef struct {
  char    protocol[8];  // "pwm", "servo", "xiaomi"
  bool    logic5v;      // jumper JP60 on 5 V: the 5V_EXT rail must be held while the motor is configured
  float   maxSpeed;     // %, applied by the node
  float   rampUpS;      // seconds from 0 to 100 % (0 = immediate)
  float   rampDownS;    // seconds from 100 to 0 % while running
  uint8_t tachoPpr;     // tacho pulses per revolution, 0 = no tacho
  // pwm
  float freqHz;
  float dutyMin;  // % at the lowest running level
  float dutyMax;  // % at 100 %
  bool  invert;
  // servo
  float rateHz;
  float pulseMinUs;  // idle and 0 %
  float pulseMaxUs;  // 100 %
  // xiaomi
  float ecoBelow;
  float boostAbove;
} motor_cfg_t;

typedef struct {
  float rpm;
  bool  rpmValid;
} motor_telemetry_t;

typedef struct {
  const char * id;                                   // "pwm", "servo", "xiaomi"
  bool         available;                            // false: known but not built yet (the node reports unsupported)
  bool ( *start )( const motor_cfg_t * t_cfg );      // configure the signal pin, output the idle level; t_cfg stays
                                                     // valid and may change live while the protocol runs
  void ( *set )( float t_level );                    // 0..100 %, called every tick while RUNNING
  void ( *idle )( void );                            // stop level, keep the signal alive
  void ( *stop )( void );                            // release the pin
  void ( *step )( uint32_t t_nowMs );                // periodic work (UART frames, RX parsing); may be NULL
  uint32_t armMs;                                    // time at idle before the first non-zero level
  bool     noRamp;                                   // the level jumps to the target (discrete modes, e.g. xiaomi)
  bool ( *telemetry )( motor_telemetry_t * t_out );  // rpm from the ESC; may be NULL
} motor_proto_t;

extern const motor_proto_t g_motorPwm;
extern const motor_proto_t g_motorServo;
extern const motor_proto_t g_motorXiaomi;
