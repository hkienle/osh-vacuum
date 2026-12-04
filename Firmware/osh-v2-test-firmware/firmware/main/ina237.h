// TI INA237 on I2C 0x45, 1 mOhm high-side shunt (motor + brush only)
#pragma once
#include "app.h"

bool     inaConfigure( void );
bool     inaPresent( void );
bool     inaRead( ina_reading_t * t_r );
bool     inaSetOcp( float t_amps );   // SOVL
float    inaOcpAmps( void );
bool     inaSetAdc( int t_adcrange, int t_avg, int t_ctUs );
int      inaAdcRange( void );
bool     inaReadReg( uint8_t t_reg, uint16_t * t_v );
bool     inaWriteReg( uint8_t t_reg, uint16_t t_v );
uint16_t inaReadDiag( void );
