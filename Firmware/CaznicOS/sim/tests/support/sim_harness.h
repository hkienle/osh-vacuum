// sim_harness.h – Fixture for tests that need a whole simulated device (services, plant, fake bus, the booted core):
// configurations written with single quotes, virtual time in 10 ms steps, button levels, replayed Qwiic devices,
// and value expectations through graph_env's GRAPH_EXPECT.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "base/err.h"
#include "graph_env.h"
#include "hal/hal.h"
#include "hal_host.h"
#include "plant.h"
#include "sim_device.h"

// Boots the simulated device (it runs configs/default.json) and records the memory baseline.
void harnessSetUp( void );

// Stops the device, frees replay files and fails if memory leaked.
void harnessTearDown( void );

// Loads a configuration (single quotes allowed) and runs 10 ms so it is active. Fails the test on errors.
void harnessLoad( const char * t_json );

// Same with a repository file ("configs/default.json").
void harnessLoadFile( const char * t_relPath );

// Advances virtual time.
void harnessRun( uint32_t t_ms );

// Electrical level of an on-board button.
void harnessButton( hal_button_t t_btn, bool t_down );

// Puts a fake device on the bus that replays test vector t_vector of drivers/<t_driver>.json at t_addr.
void harnessReplay( const char * t_driver, int t_vector, int t_muxCh, uint8_t t_addr );

// Runs in 10 ms steps until t_cond() holds or t_maxMs passed; returns the time it took, or UINT32_MAX.
uint32_t harnessRunUntil( bool ( *t_cond )( void ), uint32_t t_maxMs );

// Changes of MOT_EN seen by harnessRun / harnessRunUntil since the last call (sampled every 5 ms).
uint32_t harnessMotEnEdges( void );

// Number of a node's state, e.g. NODE_OK, read from the active graph.
int harnessNodeState( const char * t_node );
