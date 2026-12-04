// out_motor.c – Motor (PLAN §4.5 Outputs). Run request = `enable` and `speed` > 0.5 (both valid); target =
// min(speed, max_speed). Start, ramps, coast-down and switch-off are done by the motor service (PLAN §3.8c). While a
// preview is not armed the node is `disarmed`: it keeps computing and reports the level it would output.
#include <math.h>
#include <string.h>

#include "nodes/nodes.h"
#include "services/motor.h"
#include "services/safety.h"

enum { IN_SPEED, IN_ENABLE };
enum { OUT_RPM, OUT_RUNNING, OUT_LEVEL };

static const char kDescriptor[] = CZ_JSON( {
  "name": "Motor",
  "category": "output",
  "summary": "The vacuum motor on J20, controlled through the signal on J61.",
  "search": [ "motor", "fan", "lüfter", "suction", "saugen", "speed", "drehzahl", "power", "esc" ],
  "info": "Runs while Enable is on and Speed is above 0. The motor starts smoothly and coasts down before it is switched off.",
  "wide": true,
  "inputs": [
    { "id": "speed", "name": "Speed", "type": "num", "unit": "%", "range": [ 0, 100 ], "default": 0 },
    { "id": "enable", "name": "Enable", "type": "bool", "default": true }
  ],
  "outputs": [
    { "id": "rpm", "name": "Speed", "type": "num", "unit": "rpm", "decimals": 0, "range": [ 0, 40000 ], "widget": "gauge",
      "info": "Measured by the tacho wire. Invalid when no tacho signal was seen." },
    { "id": "running", "name": "Running", "type": "bool" },
    { "id": "level", "name": "Level", "type": "num", "unit": "%", "decimals": 0, "range": [ 0, 100 ], "widget": "bar",
      "info": "The level the motor signal outputs right now, after the ramps." }
  ],
  "params": [
    { "id": "protocol", "name": "Signal", "type": "enum", "hardware": true, "default": "pwm", "rebuild": true,
      "options": [ { "v": "pwm", "label": "PWM" }, { "v": "servo", "label": "Servo (RC ESC)" },
                   { "v": "xiaomi", "label": "Xiaomi UART (experimental)", "expert": true } ],
      "info": "How the motor controller expects its speed signal." },
    { "id": "logic_level", "name": "Signal level", "type": "enum", "hardware": true, "default": "3.3", "rebuild": true, "expert": true,
      "options": [ { "v": "3.3", "label": "3.3 V" }, { "v": "5", "label": "5 V" } ],
      "info": "Must match jumper JP60 on the board." },
    { "id": "max_speed", "name": "Maximum speed", "type": "num", "default": 100, "min": 0, "max": 100, "step": 1,
      "unit": "%", "setting": true },
    { "id": "ramp_up_s", "name": "Start ramp", "type": "num", "default": 0.5, "min": 0, "max": 10, "step": 0.1,
      "unit": "s", "setting": true, "info": "Time from 0 to 100 %.", "show_if": { "param": "protocol", "is": [ "pwm", "servo" ] } },
    { "id": "ramp_down_s", "name": "Slow-down ramp", "type": "num", "default": 0.3, "min": 0, "max": 10, "step": 0.1,
      "unit": "s", "info": "Time from 100 to 0 % while running. Switching off lets the motor coast.",
      "show_if": { "param": "protocol", "is": [ "pwm", "servo" ] } },
    { "id": "tacho_ppr", "name": "Tacho pulses per turn", "type": "num", "hardware": true, "default": 2, "min": 0, "max": 12, "step": 1,
      "expert": true, "info": "0 = no tacho wire connected." },
    { "id": "freq_hz", "name": "PWM frequency", "type": "num", "hardware": true, "default": 1000, "min": 50, "max": 20000, "step": 50,
      "unit": "Hz", "expert": true, "show_if": { "param": "protocol", "is": "pwm" } },
    { "id": "duty_min", "name": "Duty at lowest speed", "type": "num", "hardware": true, "default": 0, "min": 0, "max": 100, "step": 1,
      "unit": "%", "expert": true, "show_if": { "param": "protocol", "is": "pwm" } },
    { "id": "duty_max", "name": "Duty at full speed", "type": "num", "hardware": true, "default": 100, "min": 0, "max": 100, "step": 1,
      "unit": "%", "expert": true, "show_if": { "param": "protocol", "is": "pwm" } },
    { "id": "invert", "name": "Inverted signal", "type": "bool", "hardware": true, "default": false, "expert": true,
      "show_if": { "param": "protocol", "is": "pwm" } },
    { "id": "rate_hz", "name": "Pulse rate", "type": "num", "hardware": true, "default": 50, "min": 50, "max": 400, "step": 10,
      "unit": "Hz", "expert": true, "show_if": { "param": "protocol", "is": "servo" } },
    { "id": "pulse_min_us", "name": "Pulse at 0 % (µs)", "type": "num", "hardware": true, "default": 1000, "min": 500, "max": 2500,
      "step": 10, "expert": true, "show_if": { "param": "protocol", "is": "servo" } },
    { "id": "pulse_max_us", "name": "Pulse at 100 % (µs)", "type": "num", "hardware": true, "default": 2000, "min": 500, "max": 2500,
      "step": 10, "expert": true, "show_if": { "param": "protocol", "is": "servo" } },
    { "id": "eco_below", "name": "Eco mode below", "type": "num", "default": 34, "min": 0, "max": 100, "step": 1,
      "unit": "%", "show_if": { "param": "protocol", "is": "xiaomi" } },
    { "id": "boost_above", "name": "Boost mode above", "type": "num", "default": 67, "min": 0, "max": 100, "step": 1,
      "unit": "%", "show_if": { "param": "protocol", "is": "xiaomi" } }
  ],
  "resources": [ "motor" ]
} );

static void buildCfg( const node_ctx_t * t_n, motor_cfg_t * t_cfg ) {

  memset( t_cfg, 0, sizeof *t_cfg );
  strCopy( t_cfg->protocol, sizeof t_cfg->protocol, paramStr( t_n, "protocol" ) );
  t_cfg->logic5v    = paramIs( t_n, "logic_level", "5" );
  t_cfg->maxSpeed   = paramNum( t_n, "max_speed" );
  t_cfg->rampUpS    = paramNum( t_n, "ramp_up_s" );
  t_cfg->rampDownS  = paramNum( t_n, "ramp_down_s" );
  t_cfg->tachoPpr   = (uint8_t)paramNum( t_n, "tacho_ppr" );
  t_cfg->freqHz     = paramNum( t_n, "freq_hz" );
  t_cfg->dutyMin    = paramNum( t_n, "duty_min" );
  t_cfg->dutyMax    = paramNum( t_n, "duty_max" );
  t_cfg->invert     = paramBool( t_n, "invert" );
  t_cfg->rateHz     = paramNum( t_n, "rate_hz" );
  t_cfg->pulseMinUs = paramNum( t_n, "pulse_min_us" );
  t_cfg->pulseMaxUs = paramNum( t_n, "pulse_max_us" );
  t_cfg->ecoBelow   = paramNum( t_n, "eco_below" );
  t_cfg->boostAbove = paramNum( t_n, "boost_above" );
}

static err_t motorInitNode( node_ctx_t * t_n ) {

  motor_cfg_t cfg;
  buildCfg( t_n, &cfg );
  err_t err = motorClaim( &cfg );
  if ( ERR_UNSUPPORTED == err ) {

    nodeFail( t_n, "unsupported", "This motor signal is not available in this firmware yet" );
  }
  return err;
}

static err_t motorParam( node_ctx_t * t_n, const char * t_id ) {

  (void)t_id;
  motor_cfg_t cfg;
  buildCfg( t_n, &cfg );
  motorConfigure( &cfg );
  return ERR_OK;
}

static void motorDeinit( node_ctx_t * t_n ) {

  (void)t_n;
  motorRelease();
}

static void motorTick( node_ctx_t * t_n ) {

  float speed  = inNum( t_n, IN_SPEED );
  bool  run    = inValid( t_n, IN_ENABLE ) && inBool( t_n, IN_ENABLE ) && !isnan( speed ) && speed > 0.5f;
  float target = run ? nodeClamp( fminf( speed, paramNum( t_n, "max_speed" ) ), 0, 100 ) : 0;
  motorRequest( run, target );
  motor_status_t st;
  motorGetStatus( &st );
  bool disarmed = safetyInhibited();
  outNum( t_n, OUT_RPM, st.rpmValid ? st.rpm : NAN );
  outBool( t_n, OUT_RUNNING, MOTOR_RUNNING == st.state );
  outNum( t_n, OUT_LEVEL, disarmed ? target : st.level );
  if ( disarmed != ( NODE_DISARMED == t_n->status ) ) {

    nodeSetState( t_n, disarmed ? NODE_DISARMED : NODE_OK, NULL );
  }
}

const node_type_t g_node_motor = {
  .type       = "motor",
  .rev        = 1,
  .descriptor = kDescriptor,
  .init       = motorInitNode,
  .tick       = motorTick,
  .param      = motorParam,
  .deinit     = motorDeinit,
};
