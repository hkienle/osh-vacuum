// WS2812 output J60 (needs 5V_EXT)
#pragma once
#include <stdbool.h>
#include <stdint.h>

void         ledsInit( void );
void         ledsPoll( void );
bool         ledsCmd( const char * t_mode, int t_n, int t_bright, uint32_t t_rgb, int t_idx, char * t_err );
int          ledsCount( void );
int          ledsBright( void );
const char * ledsMode( void );
void         ledsShowLevel( int t_stage, int t_stages, int t_socPct );
