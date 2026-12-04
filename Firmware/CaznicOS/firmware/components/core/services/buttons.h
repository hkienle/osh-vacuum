// buttons.h – The on-board buttons (PLAN §3.8d, §4.5 `button`): 20 ms debounce, OR-ed with virtual presses from the
// app that expire unless refreshed, the press that woke the device, and `button` events.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "base/err.h"
#include "hal/hal.h"

enum {
  kButtonDebounceMs = 20,    // a level must be stable this long
  kButtonVirtualMs  = 1000,  // a virtual press must be refreshed within this time
  kButtonWakeMs     = 50,    // the wake press is held at least this long
};

// All released, no virtual presses.
void buttonsInit( void );

// Control task, every tick (10 ms): samples, debounces, expires virtual presses, posts events.
void buttonsStep( void );

// Debounced state (true = pressed).
bool buttonDown( hal_button_t t_btn );

// The state the graph's Button nodes see: released while the device menu owns the buttons (graph/menu.h).
bool buttonGraphDown( hal_button_t t_btn );
void buttonsSetOwned( bool t_owned );

// Virtual press from the app (input.button). A press lasts kButtonVirtualMs unless refreshed.
err_t buttonsVirtual( hal_button_t t_btn, bool t_down );

// Drops all virtual presses (the link was lost).
void buttonsVirtualClear( void );

// The device woke from deep sleep through t_btn: it is reported as pressed from the first tick (PLAN §3.7 step 10).
void buttonsWake( hal_button_t t_btn );

// halNowMs() of the last debounced change (for the sleep timer).
uint32_t buttonsLastChangeMs( void );

// "trig" | "plus" | "minus" | "boot".
const char * buttonName( hal_button_t t_btn );

// Inverse of buttonName; false for unknown names.
bool buttonParse( const char * t_name, hal_button_t * t_out );
