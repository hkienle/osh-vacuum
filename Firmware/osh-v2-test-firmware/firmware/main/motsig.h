// Motor signal J61: IO17 TX/PWM (not inverted), IO18 RX (inverted); modes off/pwm/servo/uart/xiaomi
#pragma once
#include "app.h"

void         motsigInit( void );
void         motsigPoll( void );
bool         motsigSetMode( const char * t_mode, link_t t_by, ctx_t * t_ctx );
const char * motsigMode( void );
bool         motsigPwm( float t_freq, float t_duty, ctx_t * t_ctx );   // <0 = keep
bool         motsigServo( float t_us, float t_hz, ctx_t * t_ctx );
bool         motsigUart( uint32_t t_baud, const char * t_fmt, ctx_t * t_ctx );
bool         motsigTx( const uint8_t * t_b, size_t t_n, ctx_t * t_ctx );
bool         motsigXiaomi( const char * t_level, ctx_t * t_ctx );
void         motsigLevels( cJSON * t_o );
bool         motsigTestSignal( bool t_force, ctx_t * t_ctx );
void         motsigIdle( void );   // signal to stop level (pwm 0 %, servo 1000 us, xiaomi off), mode kept
void         motsigStop( void );
bool         motsigActive( void );
void         motsigFill( cJSON * t_o );
