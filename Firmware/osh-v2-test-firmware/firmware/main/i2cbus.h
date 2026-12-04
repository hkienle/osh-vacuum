// I2C bus on IO8/IO9 (pull-ups on 3V3_EXT) with optional PCA9546 mux
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void     i2cInit( void );
bool     i2cPowered( void );                 // 3V3_EXT on
void     i2cBusReset( void );                // after 3V3_EXT change
void     i2cSetSpeed( uint32_t t_hz );
uint32_t i2cSpeed( void );
void     i2cSetMux( uint8_t t_addr );        // 0 = no mux
uint8_t  i2cMuxAddr( void );
bool     i2cSelect( int t_ch );              // -1 = main bus
bool     i2cProbe( uint8_t t_addr, int t_ch );
bool     i2cWrite( uint8_t t_addr, const uint8_t * t_b, size_t t_n, int t_ch );
bool     i2cWriteRead( uint8_t t_addr, const uint8_t * t_w, size_t t_wn, uint8_t * t_r, size_t t_rn, int t_ch );
bool     i2cRead( uint8_t t_addr, uint8_t * t_r, size_t t_rn, int t_ch );
bool     i2cReg8( uint8_t t_addr, uint8_t t_reg, uint8_t t_val, int t_ch );
bool     i2cReadReg( uint8_t t_addr, uint8_t t_reg, uint8_t * t_r, size_t t_rn, int t_ch );
int      i2cScan( int t_ch, uint8_t * t_out, int t_max );
void     i2cRecover( void );
void     i2cLevels( int * t_sda, int * t_scl );   // releases the bus, reads line levels
uint32_t i2cErrors( void );
