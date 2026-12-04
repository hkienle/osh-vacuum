// Switched outputs, fault line PWR_FLT_N, safety (overcurrent, link loss)
#pragma once
#include "app.h"

typedef enum { RAIL_3V3 = 0, RAIL_5V, RAIL_MOT, RAIL_BRUSH, RAIL_STAT, RAIL_COUNT } rail_t;

void        powerInit( void );
void        powerPoll( void );
bool        powerSet( rail_t t_r, bool t_on, link_t t_by, ctx_t * t_ctx );   // direct, warnings into ctx
bool        powerIsOn( rail_t t_r );
void        powerStat( const char * t_mode, float t_hz );                    // on / off / blink
const char* powerStatMode( void );
bool        powerBrushPwm( float t_hz, float t_duty, link_t t_by, ctx_t * t_ctx );
void        powerBrushPwmOff( void );
float       powerBrushHz( void );
float       powerBrushDuty( void );
void        powerEstop( const char * t_reason );               // immediate: everything off
void        powerSoftStop( const char * t_why );               // signal idle, brush off, MOT off after coast-down
void        powerSoftStopBlocking( const char * t_why );
bool        powerSoftStopping( void );
void        powerCancelSoftStop( void );
bool        powerCoasted( uint32_t t_since, bool t_sawRpm );  // >=500 ms and (tacho < 50 rpm, or 3 s if no tacho seen)
void        powerClaim( link_t t_by );
bool        powerFault( void );
uint32_t    powerFaultCount( void );
bool        powerSafety( const char * t_name );
void        powerSetSafety( const char * t_name, bool t_on );
