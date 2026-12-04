// motor.h – The motor state machine (PLAN §3.8c): OFF → STARTING → RUNNING → STOPPING → OFF, plus FAULT. It owns
// MOT_EN and the signal on J61, slew-limits the level, measures rpm from the tacho and never pulses MOT_EN.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "base/err.h"
#include "services/motor_proto.h"

typedef enum { MOTOR_OFF = 0, MOTOR_STARTING, MOTOR_RUNNING, MOTOR_STOPPING, MOTOR_FAULT, MOTOR_STATE_COUNT } motor_state_t;

enum {
  kMotorSoftStartMs    = 300,   // LM74502 soft start after MOT_EN goes high
  kMotorMinOffMs       = 500,   // MOT_EN stays low at least this long
  kMotorStopRpm        = 50,    // below this the motor counts as stopped …
  kMotorStopHoldMs     = 300,   // … for this long
  kMotorCoastNoTachoMs = 3000,  // switch-off timeout when the tacho never showed a signal during the run
  kMotorCoastTachoMs   = 8000,  // switch-off timeout otherwise
  kMotorRpmWindowMs    = 200,   // tacho counting window
};

typedef struct {
  motor_state_t state;
  float         level;     // % actually output (0 unless RUNNING)
  float         rpm;
  bool          rpmValid;  // a tacho is configured and has shown a signal (or the ESC reports rpm)
  bool          powered;   // MOT_EN high
} motor_status_t;

// OFF, no owner, MOT_EN low, signal off.
void motorInit( void );

// The motor node takes the motor with its configuration. ERR_BUSY if it is taken, ERR_UNSUPPORTED if the protocol is
// unknown or not available in this build.
err_t motorClaim( const motor_cfg_t * t_cfg );

// Live parameter change. A different protocol or logic level takes effect after the motor has stopped.
void motorConfigure( const motor_cfg_t * t_cfg );

// The owner leaves: the run request ends and the motor stops by the normal sequence.
void motorRelease( void );

// Run request and target level (0–100 %), every tick from the owner.
void motorRequest( bool t_run, float t_levelPct );

// Control task, every tick after the graph: state machine, slew, protocol, tacho.
void motorStep( void );

void          motorGetStatus( motor_status_t * t_out );
motor_state_t motorState( void );
bool          motorPowered( void );                       // MOT_EN high
const char *  motorStateName( motor_state_t t_state );    // "off" | "starting" | "running" | "stopping" | "fault"
const motor_proto_t * motorProtoFind( const char * t_id );  // NULL if unknown
