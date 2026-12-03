// log.h – Device log: a ring of recent lines for `sys.log`, mirrored to halLog and announced as `log` events.
// Lines are short English sentences for people; programs use error codes instead.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "hal/hal.h"

enum { kLogLines = 64, kLogLineMax = 96 };

// Empties the ring.
void logInit( void );

// Formats and records a line (printf style). Debug lines go to halLog only.
void logWrite( hal_log_level_t t_level, const char * t_fmt, ... ) __attribute__( ( format( printf, 2, 3 ) ) );

// Copies the most recent line number t_index (0 = newest) into t_out; returns its level, or -1 if there is none.
int logLine( size_t t_index, char * t_out, size_t t_size, uint32_t * t_ms );

// Number of lines currently held.
size_t logCount( void );

// "error" | "warn" | "info" | "debug".
const char * logLevelName( hal_log_level_t t_level );
