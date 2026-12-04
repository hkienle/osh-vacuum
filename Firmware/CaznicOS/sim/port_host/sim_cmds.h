// sim_cmds.h – The simulator-only commands of PLAN §6.3 (`caps` contains "sim"): sim.get, sim.set, sim.device.add,
// sim.device.remove, sim.inject, sim.time. Registered after every boot of the simulated device.
#pragma once

#include <stdbool.h>

// Forgets added devices, injections and the time factor (cold boot).
void simCmdsReset( void );

// Adds the sim.* command table to the protocol (after coreInit, which clears extra tables).
void simCmdsRegister( void );

// Link step: keeps injected port values forced.
void simCmdsStep( void );

// Speed factor of real-time runners (caznic-tool run, the web simulator): 1 = real time, 0 = paused.
double simCmdsSpeed( void );
