// fake_is31fl3741.h – A model of the IS31FL3741 LED matrix driver (Adafruit 5201) for the fake I2C bus, after the
// datasheet's register file: the command register 0xFD only takes a page after the 0xC5 unlock at 0xFE (one write),
// five pages (PWM 0/1, scaling 2/3, function 4), the reset register 0x3F on page 4, and 0xFC reading the address × 2.
// Shared by the simulator (sim.device.add "is31fl3741") and the node's host test, which also reads the counters.
#ifndef FAKE_IS31FL3741_H
#define FAKE_IS31FL3741_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/err.h"

typedef struct {
  uint8_t  regs[5][256];
  uint8_t  page;
  bool     unlocked;    // 0xFE was written 0xC5: the next write to 0xFD selects a page
  uint8_t  ptr;
  uint8_t  id;          // what 0xFC reads (address × 2)
  int      resets;      // 0xAE written to 0x3F on page 4
  int      badSelects;  // writes to 0xFD without the unlock (ignored by the chip)
  uint32_t pwmWrites;   // PWM register bytes written
  int32_t  pwmAtRun;    // PWM bytes written before the first switch to normal operation (-1 = not yet)
} fake_is31_t;

// Power-on state; keeps `id`.
void fakeIs31PowerOn( fake_is31_t * t_d );

// fake_dev_fn for fakeI2cAdd (fake_i2c.h).
err_t fakeIs31Xfer( void * t_ctx, const uint8_t * t_w, size_t t_wn, uint8_t * t_r, size_t t_rn );

#endif
