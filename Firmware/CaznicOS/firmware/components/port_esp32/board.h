// board.h – Pin map of Main PCB V2 (ESP32-S3-WROOM-1-N16R8). Only port_esp32 knows pin numbers (PLAN §3.1).
// Source: netlist Hardware/v2/Main PCB, the same map the V2 test suite runs on.
#pragma once

// ---------------------------------------------------------------- power
#define PIN_EN_3V3_EXT  1   // U16 AP2553 enable, active high, 100k pull-down: I2C pull-ups, INA237, NTC divider
#define PIN_EN_5V_EXT   3   // U17 AP2553 enable, active high, 100k pull-down: LED strip J60
#define PIN_MOT_EN     42   // LM74502 + Q20 (battery to J20) and U62 (V_MOT), active high
#define PIN_BRUSH_EN   45   // Q25 -> Q24, active high; strapping pin (VDD_SPI), low through R15 at reset
#define PIN_PWR_FLT_N  39   // wired-OR of INA237 ALERT and U16/U17/U62 FAULT, active low, 47k pull-up

// ---------------------------------------------------------------- user interface
#define PIN_BOOT        0   // SW2, active low, 10k pull-up
#define PIN_BTN_TRIG   14   // active low, 10k pull-up to +3V3, RTC GPIO (deep-sleep wake)
#define PIN_BTN_PLUS   15   // active low, 10k pull-up to +3V3, RTC GPIO
#define PIN_BTN_MINUS  21   // active low, 10k pull-up to +3V3, RTC GPIO
#define PIN_STAT_LED   38   // D2, active low
#define PIN_WS2812     41   // J60 data via SN74LVC1T45 (5V_EXT)

// ---------------------------------------------------------------- motor connector J61
#define PIN_MOT_TX     17   // J61 pin 2 via SN74LVC1T45 (V_MOT level), not inverted: PWM or UART TX
#define PIN_MOT_RX     18   // J61 pin 3 via NPN Q60, inverted: UART RX
#define PIN_TACHO      16   // J61 pin 4 via NPN Q61, inverted: connector rising edge = GPIO falling edge

// ---------------------------------------------------------------- analog and I2C
#define PIN_NTC_ADC     4   // ADC1 channel 3, 10k pull-up to 3V3_EXT, 1k series
#define PIN_I2C_SDA     8   // 2k2 pull-up to 3V3_EXT
#define PIN_I2C_SCL     9   // 2k2 pull-up to 3V3_EXT

// ---------------------------------------------------------------- J40 expansion header (2×7, not populated)
// Unprotected 3.3 V logic. SCL/SDA on J40 are the I2C bus above.
#define PIN_J40_CS     10   // SPI chip select
#define PIN_J40_MOSI   11
#define PIN_J40_SCK    12
#define PIN_J40_MISO   13
#define PIN_J40_IO2     2   // second chip select, a display's D/C, or the RS-485 direction; floats at reset
#define PIN_J40_TXD    43   // TXD0 pad: the debug console, or UART1 TX while a module uses the J40 UART
#define PIN_J40_RXD    44   // RXD0 pad
