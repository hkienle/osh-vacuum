// battery.h – The on-board INA237 (0x45, 1 mΩ high-side shunt in the motor and brush path): setup, readings at 20 Hz,
// battery cell count detection and the over-current alert threshold (PLAN §3.7 step 6, §3.8, §4.5 `battery`).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "base/err.h"

enum {
  kBatteryPeriodMs  = 50,    // reading period (20 Hz)
  kBatteryStaleMs   = 250,   // older readings are invalid (PLAN §3.4)
  kBatteryRetryMs   = 1000,  // setup retry while the INA237 does not answer
  kBatteryCellsMin  = 3,
  kBatteryCellsMax  = 7,
  kInaManufacturer  = 0x5449,  // MANUFACTURER_ID "TI"
  kInaDiagShuntOver = 1 << 6,  // DIAG_ALRT SHNTOL: shunt voltage over SOVL (over-current)
  kInaDiagTempOver  = 1 << 7,  // DIAG_ALRT TMPOL
};

typedef struct {
  bool     present;    // the INA237 answered its last access
  bool     valid;      // a reading younger than kBatteryStaleMs exists
  bool     onBattery;  // bus voltage ≥ 2 V; below that the board runs from USB only
  float    voltage;    // V, battery side of the shunt
  float    current;    // A, motor + brush only (hardware)
  float    power;      // W
  float    dieC;       // °C, INA237 die
  uint8_t  cells;      // detected cell count (3–7), 0 = not detected yet
  uint32_t ageMs;      // since the last good reading (UINT32_MAX = never)
} battery_t;

// Forgets the setup and all readings; the alert threshold returns to 20 A.
void batteryInit( void );

// io task, every slot: (re)configures the INA237 when 3V3_EXT came on, reads it every kBatteryPeriodMs.
void batteryStep( void );

// Latest state (copied under a critical section; any task).
void batteryGet( battery_t * t_out );

// Over-current alert threshold in A (protect.current_a, 1–24). Written to SOVL by the io task.
void  batterySetOcp( float t_amps );
float batteryOcp( void );

// Puts the INA237 into shutdown before deep sleep (PLAN §3.9).
void batteryShutdown( void );

// Reads DIAG_ALRT, which clears the latched alert flags (safety task, after the fault line went low).
err_t batteryReadAlert( uint16_t * t_diag );
