// safety.h – Decides whether the power outputs (motor, brush) may be on (PLAN §3.8): the fault-line bookkeeping after
// the hard cut, supervised limits, the control-task watchdog, the stop latch and the preview / boot inhibit. It knows
// nothing about graphs; motor and brush ask it every step. safetyStep and safetyWatchdog are in caznic/core.h.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "base/err.h"
#include "caznic/core.h"

typedef enum {
  FAULT_OVERCURRENT = 0,   // over the peak limit (INA237 alert) or over the current limit for too long: hard cut,
                           // latched until safety.reset
  FAULT_UNDERVOLTAGE,      // below cells × cell_min_v for 1 s: soft stop, clears 0.3 V per cell higher
  FAULT_OVERTEMP,          // NTC above ntc_max_c: soft stop, clears 10 K lower
  FAULT_OVERTEMP_BOARD,    // INA237 die > 100 °C or chip > 95 °C: soft stop, clears 10 K lower
  FAULT_RAIL_3V3,          // load switch of 3V3_EXT: hard cut, rail stays off until safety.reset
  FAULT_RAIL_5V,           // load switch of 5V_EXT: same
  FAULT_POWER,             // fault line low and no other source found: hard cut, latched
  FAULT_STALL,             // control task stalled > 300 ms: hard cut, latched
  FAULT_NO_CURRENT_SENSE,  // INA237 silent for 500 ms while the motor is powered: soft stop, clears when it answers
  FAULT_COUNT
} safety_fault_t;

enum {
  kSafetyStallMs      = 300,   // control watchdog
  kSafetyStallResetMs = 2000,  // the watchdog resets the system after this long
  kSafetyUnderMs      = 1000,  // under-voltage must persist this long (load sag)
  kSafetyNoSenseMs    = 500,
  kSafetyStopHoldMs   = 1000,  // TRIG + PLUS + MINUS held this long = stop latch
  kSafetyProbeMs      = 20,    // time per rail while looking for a faulty load switch
  kSafetyPeakMsMax    = 2000,  // longest time the current limit may be exceeded
};

// The highest peak limit: the current sense reads up to 40.96 A, and the 25 A fuse carries 140 % for much longer
// than kSafetyPeakMsMax.
#define kSafetyPeakAMax 35.0f

// Current: above peakA the INA237 alert cuts at once (every 1 ms conversion is compared). Between currentA and peakA
// the motor may run for up to peakMs (a motor starting draws more than it runs on), judged by the averaged reading
// (50 ms); longer is an over-current too. peakMs 0: above currentA cuts at the next reading.
typedef struct {
  float    currentA;  // protect.current_a, 1–24 A (fuse 25 A)
  float    peakA;     // protect.peak_a, currentA–35 A
  uint16_t peakMs;    // protect.peak_ms, 0–2000 ms
  uint8_t  cells;     // protect.cells, 0 = detected from the resting voltage, else 3–7
  float    cellMinV;  // protect.cell_min_v
  float    ntcMaxC;   // protect.ntc_max_c
} safety_limits_t;

// Default limits (20 A, peaks to 30 A for 500 ms, auto, 3.0 V, 80 °C), no faults, boot inhibit on, fault handler
// installed.
void safetyInit( void );

// Protection limits (sys.set). Values out of range are clamped (the peak limit to at least the current limit). The
// peak limit goes to the INA237 alert.
void safetySetLimits( const safety_limits_t * t_limits );
void safetyGetLimits( safety_limits_t * t_out );

// The control task calls this every tick (feeds the watchdog).
void safetyControlAlive( void );

// ---------------------------------------------------------------- session rules (PLAN §3.8d)

void  safetyStop( void );   // stop latch: outputs off until safetyReset (any link, STOP button)
err_t safetyReset( void );  // clears the stop latch and latched faults; a cause still present raises them again
bool  safetyStopped( void );

void safetyBootDone( void );               // lifts the boot inhibit (PLAN §3.7 step 9)
void safetySetPreview( bool t_preview );   // a preview graph runs: outputs inhibited until armed
bool safetyPreview( void );
// safety.arm. Cleared (with an `armed` event) when the preview ends, on STOP and on a latched (hard-cut) fault, when
// the preview's controlling app is gone, and when a new graph adds a module that moves or commands (graph/runtime.h).
void safetyArm( bool t_armed );
bool safetyArmed( void );
void safetySetMenu( bool t_open );         // the device menu is open: outputs inhibited (graph/menu.h)
bool safetyMenu( void );
void safetySetLinked( bool t_linked );     // an app session is connected (device node, telemetry)
bool safetyLinked( void );
// The session that controlled the preview ended (or the last session): until a controlling session is back or the
// preview ends, actuators are held, and the arm is dropped at once, even while other sessions stay connected.
void safetySetUnattended( bool t_on );
void safetySetShutdown( bool t_on );       // sleep or a reset is coming: actuators are held first (link/device.c)

// ---------------------------------------------------------------- queries (any task)

bool         safetyOutputsAllowed( void );  // not blocked and not inhibited
bool         safetyBlocked( void );         // a fault, the stop latch, or a fault line not yet examined
bool         safetyInhibited( void );       // boot, unarmed preview or device menu (outputs off, nothing is wrong)
// Driver actuators (proposal §2.5) are held – their safe bytes sent, nothing else – whenever the outputs are not
// allowed, while a preview runs without its controlling app (until it is dropped), and before sleep or a reset.
bool         safetyActuatorsHeld( void );
bool         safetyHardCut( void );         // a latched hard-cut fault is active
uint32_t     safetyFaults( void );          // bit mask of safety_fault_t
const char * safetyFaultName( safety_fault_t t_fault );
const char * safetyStateName( void );       // "fault" | "stopped" | "inhibited" | "ok"
