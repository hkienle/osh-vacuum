// port_esp32.h – What app_main calls besides hal.h: bring the board up, mount storage, start the links.
// The order is the boot sequence of PLAN §3.7; everything else the core reaches through hal/hal.h.
#pragma once

#include "base/err.h"

// Boot step 2: power outputs driven low, STAT LED on, fault ISR armed, buttons, ADC, tacho, LED strip and I2C pins
// ready. Call first: until then MOT_EN and BRUSH_EN are held low only by their pull-down resistors.
void halInit( void );

// Boot step 5: mounts the LittleFS partition "storage" (formats it on first boot) and creates /cfg, /drv and /sys.
// ERR_STORAGE if the partition cannot be mounted even after formatting; the core then runs without stored files.
err_t halFsMount( void );

// Boot step 9: starts USB (USB-Serial-JTAG) and Bluetooth (NimBLE, Nordic UART Service, advertised as t_name).
// Received bytes go to linkRxBytes() from the USB reader task and from the NimBLE host task.
void halLinksStart( const char * t_name );
