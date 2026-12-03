// drv_display.c – Panel rendering for display drivers; the drawing itself is the gfx service.
#include "driver/drv_display.h"

#include <math.h>
#include <string.h>

size_t drvDisplayBytes( const drv_model_t * t_m ) {

  return t_m->isDisplay ? gfxBytes( t_m->display.width, t_m->display.height ) : 0;
}

void drvDisplayRender( const drv_model_t * t_m, uint8_t * t_fb, const drv_panel_t * t_panel ) {

  gfx_fb_t fb = { .buf = t_fb, .width = t_m->display.width, .height = t_m->display.height };
  if ( !t_panel->on ) {

    gfxClear( &fb );
    return;
  }
  const char * lines[kGfxLines];
  for ( int k = 0; k < kGfxLines; ++k ) {

    lines[k] = t_panel->lines[k];
  }
  gfxPanel( &fb, lines, t_panel->scale, t_panel->bar );
}

bool drvDisplaySame( const drv_panel_t * t_a, const drv_panel_t * t_b ) {

  bool same = ( ( isnan( t_a->bar ) && isnan( t_b->bar ) ) || t_a->bar == t_b->bar ) && t_a->on == t_b->on &&
              t_a->scale == t_b->scale;
  for ( int k = 0; same && k < kGfxLines; ++k ) {

    same = 0 == strncmp( t_a->lines[k], t_b->lines[k], sizeof t_a->lines[k] );
  }
  return same;
}
