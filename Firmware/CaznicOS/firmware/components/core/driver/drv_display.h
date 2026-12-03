// drv_display.h – Display profile of drivers (PLAN §5.3.2): renders the standard display inputs (line1…line4, bar,
// on) into the framebuffer that the driver's `flush` sequence sends with fb / fb_pages.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "caznic/limits.h"
#include "driver/drv_model.h"
#include "services/gfx.h"

// What the panel shows: four lines in internal text form, the bar in percent (NaN = no bar), on/off and text size.
typedef struct {
  char    lines[kGfxLines][kTextMax + 1];
  float   bar;
  bool    on;
  uint8_t scale;
} drv_panel_t;

// Framebuffer bytes of a display driver (0 for other drivers).
size_t drvDisplayBytes( const drv_model_t * t_m );

// Renders t_panel into t_fb (drvDisplayBytes bytes). A panel that is off renders blank.
void drvDisplayRender( const drv_model_t * t_m, uint8_t * t_fb, const drv_panel_t * t_panel );

// True if two panels look the same (the flush can be skipped).
bool drvDisplaySame( const drv_panel_t * t_a, const drv_panel_t * t_b );
