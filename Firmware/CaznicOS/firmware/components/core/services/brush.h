// brush.h – The brush output BRUSH_EN (J22, PLAN §4.5 `brush`): on/off only, gated by safety like the motor. A request
// seen while safety blocked or inhibited the outputs must be released once before it may switch on again.
#pragma once

#include <stdbool.h>

#include "base/err.h"

// Off, no owner.
void brushInit( void );

// The `brush` node takes the output. ERR_BUSY if it is taken.
err_t brushClaim( void );

// Gives it back; the output switches off at the next step.
void brushRelease( void );

// Requested level, every tick from the owner.
void brushRequest( bool t_on );

// Control task, every tick: drives BRUSH_EN.
void brushStep( void );

// True while BRUSH_EN is driven high.
bool brushOn( void );
