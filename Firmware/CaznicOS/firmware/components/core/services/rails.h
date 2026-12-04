// rails.h – The switched supply rails 3V3_EXT and 5V_EXT (PLAN §3.8c): reference counted holds, blocking after a
// load-switch fault, and a generation counter so I2C users re-initialise after the rail came back.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "hal/hal.h"

enum { kRailSettleMs = 5 };  // after 3V3_EXT switches on: wait before the first I2C transaction

// All rails off, no holds, nothing blocked.
void railsInit( void );

// Adds a hold; the rail switches on with the first hold unless it is blocked.
void railsHold( hal_rail_t t_rail );

// Removes a hold; the rail switches off with the last one. Unbalanced calls are ignored.
void railsRelease( hal_rail_t t_rail );

// Forces a rail off (load-switch fault, PLAN §3.8b) or lifts that; when lifted the rail follows its holds again.
void railsBlock( hal_rail_t t_rail, bool t_blocked );
bool railsBlocked( hal_rail_t t_rail );

// True while the rail is switched on.
bool railsOn( hal_rail_t t_rail );

// Number of holds (for tests and the sys frame).
uint8_t railsHolds( hal_rail_t t_rail );

// Counts the off → on transitions of a rail since railsInit; users compare it to re-initialise their devices.
uint32_t railsGeneration( hal_rail_t t_rail );

// Milliseconds since the rail last switched on, 0 while it is off.
uint32_t railsOnForMs( hal_rail_t t_rail );

// "3v3" | "5v" (keys of the sys frame).
const char * railName( hal_rail_t t_rail );
