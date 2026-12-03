// leds.h – The WS2812 strip on J60 (PLAN §3.8c, §4.5 `led_strip`): pixel ranges claimed by nodes, a frame buffer
// written in the control task, and refresh in the io task with the estimated current capped for the 5V_EXT rail.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "base/err.h"

enum {
  kLedsMinFrameMs  = 20,    // refresh at most 50 Hz, only when changed
  kLedsCapMa       = 1000,  // 5V_EXT budget (the switch limits at 1.16–1.34 A)
  kLedsCapUsbMa    = 300,   // when the board runs from USB only
  kLedsPixelFullMa = 60,    // estimated current of one pixel at full white
  kLedsMaxRanges   = 16,
};

// No ranges, all pixels off.
void ledsInit( void );

// A node takes pixels t_first … t_first + t_count − 1 (holds 5V_EXT while any range exists). ERR_RANGE beyond the
// strip limit, ERR_IN_USE when overlapping another range, ERR_BUSY when the range table is full.
err_t ledsClaim( uint16_t t_first, uint16_t t_count );

// Gives a range back; its pixels go dark.
void ledsRelease( uint16_t t_first, uint16_t t_count );

// Sets one pixel (0xRRGGBB, before the current cap). Control task; ignored outside the strip limit.
void ledsSet( uint16_t t_index, uint32_t t_rgb );

// io task, every slot: writes the frame when it changed (at most every kLedsMinFrameMs), scaled to the current cap.
void ledsStep( void );

// Pixels driven: the end of the highest claimed range.
uint16_t ledsLength( void );

// The last frame written to the strip as 0xRRGGBB values (after the cap), for the app's mirror. Returns the count.
uint16_t ledsSnapshot( uint32_t * t_out, uint16_t t_max );

// Estimated strip current of the last frame in mA, and whether the cap scaled it down.
float ledsCurrentMa( void );
bool  ledsLimited( void );

// Increments with every frame written (the mirror sends only changed frames).
uint32_t ledsFrameCount( void );
