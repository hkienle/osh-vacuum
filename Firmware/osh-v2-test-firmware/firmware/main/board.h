// Main PCB V2 – pin map and fixed constants (netlist Hardware/v2/Main PCB, COMMIT 31ACDF0)
#pragma once

#define PIN_BOOT        0   // SW2, active low, 10k pull-up
#define PIN_EN_3V3_EXT  1   // U16 AP2553 enable, active high, 100k pull-down
#define PIN_EXP_IO2     2   // J40 pin 13
#define PIN_EN_5V_EXT   3   // U17 AP2553 enable, active high, 100k pull-down
#define PIN_NTC_ADC     4   // ADC1_CH3, 10k pull-up to 3V3_EXT, 1k series
#define PIN_I2C_SDA     8   // 2k2 pull-up to 3V3_EXT
#define PIN_I2C_SCL     9
#define PIN_EXP_CS     10   // J40 pin 5
#define PIN_EXP_MOSI   11   // J40 pin 7
#define PIN_EXP_SCK    12   // J40 pin 6
#define PIN_EXP_MISO   13   // J40 pin 8
#define PIN_BTN_TRIG   14   // active low, 10k pull-up to +3V3, RTC GPIO
#define PIN_BTN_PLUS   15
#define PIN_TACHO      16   // J61 pin 4 via NPN Q61, inverted
#define PIN_MOT_TX     17   // J61 pin 2 via SN74LVC1T45 (V_MOT), not inverted
#define PIN_MOT_RX     18   // J61 pin 3 via NPN Q60, inverted
#define PIN_BTN_MINUS  21
#define PIN_STAT_LED   38   // D2, active low
#define PIN_PWR_FLT_N  39   // wired-OR: INA237 ALERT, U16/U17/U62 FAULT, active low, 47k pull-up
#define PIN_WS2812     41   // J60 via SN74LVC1T45 (5V_EXT)
#define PIN_MOT_EN     42   // LM74502 + Q20, U62 (V_MOT), LED D23; active high
#define PIN_TXD0       43   // J40 pin 11
#define PIN_RXD0       44   // J40 pin 12
#define PIN_BRUSH_EN   45   // Q25 -> Q24, LED D28; active high; strapping pin (must be low at reset)

#define INA237_ADDR      0x45
#define SHUNT_OHM        0.001f
#define NTC_PULLUP_OHM   10000.0f
#define LINK_TIMEOUT_MS  3000
#define FW_VERSION       "0.2.0"
#define BOARD_NAME       "OSH Main PCB V2"
