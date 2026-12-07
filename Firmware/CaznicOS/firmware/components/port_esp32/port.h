// port.h – Init functions of the port's modules, called in this order by halInit() (hal_sys.c).
// Private to port_esp32; the core sees only hal/hal.h.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "hal/hal.h"

void portPowerInit( void );   // hal_power.c: enables and rails low, fault ISR armed
void portGpioInit( void );    // hal_gpio.c: buttons as inputs, STAT LED on
void portMotorInit( void );   // hal_motor.c: J61 signal pins idle, tacho counter running
void portAdcInit( void );     // hal_adc.c: NTC channel and chip temperature sensor
void portLedsInit( void );    // hal_leds.c: RMT channel for the LED strip, strip dark
void portI2cInit( void );     // hal_i2c.c: silences the driver's per-transaction error log

// Transports behind halLinkWrite / halLinkConnected (hal_link.c). Writes return the bytes accepted and never wait.
void   portUsbStart( void );                               // link_usb.c
size_t portUsbWrite( const uint8_t * t_buf, size_t t_n );
bool   portUsbConnected( void );
void   portBleStart( const char * t_name );                // link_ble.c
size_t portBleWrite( const uint8_t * t_buf, size_t t_n );
bool   portBleConnected( void );
void   portBleSet( const char * t_name, hal_ble_t t_state );  // name and visibility, see halBleSet

// J40 IO2 is a chip select, a display's D/C line or the RS-485 direction (hal_spi.c, hal_uart.c). Whoever takes it
// for one role makes hal_spi.c forget the others, so a cached SPI device never drives a pad routed elsewhere.
void portSpiForgetIo2( void );
// True while the J40 UART is open in RS-485 mode: IO2 is its direction line, which releasing SPI must not touch.
bool portUartRs485( void );
