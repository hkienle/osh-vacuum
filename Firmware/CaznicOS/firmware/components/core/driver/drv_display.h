// drv_display.h – Display profile of drivers (PLAN §5.3.2, proposal §3): the screens of a display node, their input
// slots, and rendering a view into the framebuffer that the driver's `flush` sequence sends with fb / fb_pages.
//
// Inputs of every display node, in this order: per screen 1–4 four text slots and a bar (screen 1: line1…line4, bar,
// as before screens existed; screen n: s<n>_1…s<n>_4, s<n>_bar), then show (num, the screen shown) and on (bool).
// Parameters added by the loader: screen1…screen4, labels1…labels4, icon1…icon4, decimals and text_size.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "driver/drv_model.h"
#include "services/screens.h"

enum {
  kDrvDispSlots   = kScrSlots + 1,           // input slots per screen: four texts and the bar
  kDrvDispShow    = kScrMax * kDrvDispSlots, // index of the input "show"
  kDrvDispOn,                                // index of the input "on"
  kDrvDispInputs,                            // inputs of a display node
  kDrvDispParams  = 14,                      // parameters the loader adds besides addr and mux_ch
  kDrvDispOwnMax  = kMaxParamsPerNode - 2 - kDrvDispParams,  // parameters a display driver may declare
};

// Id of input slot t_slot (0–3 texts, 4 = bar) of screen t_screen (0–3).
void drvDisplayPortId( uint8_t t_screen, uint8_t t_slot, char * t_out, size_t t_size );

// Framebuffer bytes of a display driver (0 for other drivers).
size_t drvDisplayBytes( const drv_model_t * t_m );

// Renders t_view into t_fb (drvDisplayBytes bytes).
void drvDisplayRender( const drv_model_t * t_m, uint8_t * t_fb, const scr_view_t * t_view );
