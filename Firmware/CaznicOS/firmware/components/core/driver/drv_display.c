// drv_display.c – Display nodes: input ids and rendering; the drawing itself is the screens service.
#include "driver/drv_display.h"

#include <stdio.h>

#include "services/gfx.h"

void drvDisplayPortId( uint8_t t_screen, uint8_t t_slot, char * t_out, size_t t_size ) {

  if ( 0 == t_screen && t_slot >= kScrSlots ) {

    snprintf( t_out, t_size, "bar" );
  } else if ( 0 == t_screen ) {

    snprintf( t_out, t_size, "line%u", (unsigned)t_slot + 1 );
  } else if ( t_slot < kScrSlots ) {

    snprintf( t_out, t_size, "s%u_%u", (unsigned)t_screen + 1, (unsigned)t_slot + 1 );
  } else {

    snprintf( t_out, t_size, "s%u_bar", (unsigned)t_screen + 1 );
  }
}

size_t drvDisplayBytes( const drv_model_t * t_m ) {

  return t_m->isDisplay ? gfxBytes( t_m->display.width, t_m->display.height ) : 0;
}

void drvDisplayRender( const drv_model_t * t_m, uint8_t * t_fb, const scr_view_t * t_view ) {

  gfx_fb_t fb = { .buf = t_fb, .width = t_m->display.width, .height = t_m->display.height };
  scrRender( &fb, t_view );
}
