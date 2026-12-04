// plant.h – Simulated physics behind the host HAL (PLAN §2 sim/port_host): battery with internal resistance, motor
// speed and tacho from the J61 signal, motor and brush current, the INA237 on the fake I2C bus, the NTC divider, chip
// temperature and injectable faults that pull the fault line low like the real hardware.
#pragma once

#include <stdbool.h>
#include <stdint.h>

// RAIL_*: that load switch reports while its rail is on. MOTOR_SWITCH: the V_MOT switch (U62) reports while motor or
// brush are switched on, so cutting them releases the line at once.
typedef enum {
  PLANT_FAULT_NONE = 0,
  PLANT_FAULT_OVERCURRENT,
  PLANT_FAULT_RAIL_3V3,
  PLANT_FAULT_RAIL_5V,
  PLANT_FAULT_MOTOR_SWITCH
} plant_fault_t;

typedef struct {
  float         batteryV;    // open-circuit battery voltage; 0 = no battery (USB only)
  float         batteryOhm;  // internal resistance
  float         ntcC;        // probe temperature, NAN = no probe connected
  float         chipC;       // ESP32 internal sensor
  float         inaDieC;     // INA237 die temperature
  bool          tacho;       // the motor's tacho wire is connected
  uint8_t       tachoPpr;    // pulses per revolution of the simulated motor
  float         inertiaS;    // time constant from signal to speed
  float         maxRpm;      // speed at 100 %
  float         motorA;      // motor current at full speed (grows with the square of the speed)
  float         brushA;      // brush current while BRUSH_EN is on
  plant_fault_t fault;
  bool          inaPresent;  // the INA237 answers on the bus
} plant_cfg_t;

// Default plant (24 V battery, NTC at 25 °C, motor with tacho) and the INA237 model at 0x45 on the fake bus. Call
// after fakeI2cReset and halHostReset.
void plantReset( void );

// The plant parameters; change them at any time (sim.set, tests).
plant_cfg_t * plantCfg( void );

// Advances the physics by t_dtMs and drives the HAL inputs (tacho, NTC, chip temperature, fault line).
void plantStep( uint32_t t_dtMs );

float plantRpm( void );       // simulated motor speed
float plantLevel( void );     // drive level 0–100 % the motor sees (0 without MOT_EN or battery)
float plantCurrentA( void );  // current through the shunt
float plantBusV( void );      // battery voltage under load
