// sim_device.h – A complete simulated device: host HAL, fake I2C bus, plant and the real core booted with the
// embedded drivers and default configuration, driven on the virtual clock in the task order of the device.
// Used by the tests, `caznic-tool run` and the WASM simulator.
#pragma once

#include <stdbool.h>
#include <stdint.h>

// Cold boot: resets the board, the bus and the plant, then runs coreInit.
void simDeviceStart( void );

// Reset (sys.reboot, watchdog): the core starts again; the bus devices and the plant stay as they are.
void simDeviceReboot( void );

// Frees what coreInit allocated.
void simDeviceStop( void );

// Advances virtual time by t_ms in 5 ms slots: plant, safety and control (every 10 ms), io, link (every 5 ms) and
// the 100 ms watchdog timer, in device priority order. A reset the core requested reboots the device after its slot;
// while asleep only the plant runs and a pressed TRIG, PLUS or MINUS boots it again.
void simDeviceRun( uint32_t t_ms );

// Stops calling controlStep (to test the watchdog) or resumes.
void simDeviceStallControl( bool t_stalled );

// True after halSleep until a button press wakes the device.
bool simDeviceAsleep( void );
