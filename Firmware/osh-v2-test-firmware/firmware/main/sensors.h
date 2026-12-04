// INA237 polling + battery bookkeeping, NTC, chip temperature
#pragma once
#include "app.h"

void  sensorsInit( void );
void  sensorsPoll( void );
void  sensorsSetCells( int t_n );
int   sensorsCells( void );
float sensorsCellV( void );
int   sensorsSoc( void );   // -1 unknown
void  sensorsSetNtc( float t_b, float t_r25 );
float sensorsNtcB( void );
float sensorsNtcR25( void );
void  sensorsResetAcc( void );
