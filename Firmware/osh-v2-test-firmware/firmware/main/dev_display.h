// Monochrome I2C OLEDs: SSD1306 (128x64, 128x32) and SH1107 (128x128), own framebuffer + 5x7 font
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
  uint8_t   addr;
  int       ch;
  uint8_t   w, h;
  bool      sh1107;
  uint8_t * fb;  // w * h / 8
} disp_t;

bool dispBegin( disp_t * t_d );
void dispClear( disp_t * t_d );
void dispPixel( disp_t * t_d, int t_x, int t_y, bool t_on );
void dispText( disp_t * t_d, int t_x, int t_y, const char * t_s );
void dispTestPattern( disp_t * t_d );
bool dispShow( disp_t * t_d );
void dispContrast( disp_t * t_d, uint8_t t_v );
void dispInvert( disp_t * t_d, bool t_on );
void fontDraw( char t_c, void ( *t_px )( void * t_ctx, int t_x, int t_y ), void * t_ctx, int t_x, int t_y );
