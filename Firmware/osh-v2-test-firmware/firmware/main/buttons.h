#pragma once
#include <stdbool.h>

typedef enum { BTN_TRIG = 0, BTN_PLUS, BTN_MINUS, BTN_BOOT, BTN_COUNT } btn_t;

void         buttonsInit( void );
void         buttonsPoll( void );
bool         buttonsDown( btn_t t_b );
unsigned     buttonsCount( btn_t t_b );
const char * buttonsName( btn_t t_b );
bool         buttonsPressed( btn_t t_b );   // consumes a press event
bool         buttonsReleased( btn_t t_b );  // consumes a release event
