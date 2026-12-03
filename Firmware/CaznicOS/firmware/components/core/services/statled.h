// statled.h – The STAT LED (PLAN §3.8): system blink codes (on = running, slow blink = safe mode, two short blinks =
// fault, off = sleep) unless a `status_led` node has taken it.
#pragma once

#include <stdbool.h>

#include "base/err.h"

typedef enum { STATLED_RUN = 0, STATLED_SAFE, STATLED_SLEEP } statled_mode_t;

// System mode RUN, no owner.
void statledInit( void );

// System mode (boot logic). A safety fault overrides RUN and SAFE with the fault code.
void statledSetMode( statled_mode_t t_mode );

// A node takes the LED from the system codes. ERR_BUSY if it is taken.
err_t statledClaim( void );
void  statledRelease( void );

// Node level: on, optionally blinking at t_blinkHz (50 % duty; 0 = steady).
void statledSet( bool t_on, float t_blinkHz );

// Control task, every tick: drives the LED.
void statledStep( void );
