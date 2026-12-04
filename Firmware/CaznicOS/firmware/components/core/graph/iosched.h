// iosched.h – The io task's scheduler (PLAN §3.8, §5.4, §5.6): starts, polls, writes and stops the I/O nodes of the
// running graph (driver nodes and native nodes with I/O hooks), with retries, `missing` detection and rate limits.
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum { IO_PHASE_START = 0, IO_PHASE_RUN } iosched_phase_t;

// The hook a node waits for (it returned ERR_PENDING; M23 contract §2.10).
typedef enum { IO_BUSY_NONE = 0, IO_BUSY_START, IO_BUSY_POLL, IO_BUSY_WRITE } iosched_busy_t;

enum {
  kIoRetryMissingMs = 1000,  // re-probe period of a node that does not answer
  kIoRetryErrorMs   = 5000,  // retry period after any other start failure
  kIoMaxFails       = 3,     // consecutive failed polls, writes or probes before the node counts as missing
  kIoMaxTraps       = 3,     // traps or exhausted budgets in a row before a code block is stopped
  kIoProbeMs        = 500,   // a running node silent this long is probed; also the re-check after a lost device
  kIoCheckMs        = 10,    // after a bus error: the probe that tells a glitch from a lost device
};

// One pass of the io task: runs the stop hooks of nodes that left with the last swap, applies the bus settings
// (speed, multiplexer) of a newly active configuration, then runs every hook that is due in the active graph.
// Call it every 1–5 ms from the io task (the simulator calls it between ticks).
void ioschedStep( void );

// True once every actuator node of the running graph is held (safe bytes sent) or not started, as safety asks
// before sleep and resets (safetyActuatorsHeld); true when there is none. Any task.
bool ioschedActuatorsHeld( void );

// Forgets which configuration's bus settings are applied (after runtimeInit, in tests and at boot).
void ioschedReset( void );

// 3V3_EXT came back after being off: every I/O node runs its start hook again and the bus settings are re-applied.
void ioschedRestartAll( void );
