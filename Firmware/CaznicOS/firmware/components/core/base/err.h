// err.h – Error codes of the core and the problem list that carries error details to the user.
// Codes map 1:1 to the protocol error codes (PLAN §6.4) and the driver runtime codes (§5.4).
#pragma once

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
  ERR_OK = 0,
  // Protocol and system codes (PLAN §6.4)
  ERR_BAD_JSON,
  ERR_UNKNOWN_CMD,
  ERR_BAD_ARGS,
  ERR_BUSY,
  ERR_NOT_FOUND,
  ERR_EXISTS,
  ERR_IN_USE,
  ERR_TOO_LARGE,
  ERR_CRC,
  ERR_EXPIRED,
  ERR_INVALID_GRAPH,
  ERR_INVALID_DRIVER,
  ERR_I2C,
  ERR_REFUSED,
  ERR_STORAGE,
  ERR_UNSUPPORTED,
  ERR_INTERNAL,
  ERR_NO_MEMORY,  // reported as "internal" on the wire
  // Bus and driver runtime codes (PLAN §5.4)
  ERR_NACK,
  ERR_BUS,
  ERR_TIMEOUT,
  ERR_CHECK,
  ERR_RANGE,
  ERR_BUDGET,
  // Code blocks (M23)
  ERR_TRAP,     // a code block trapped
  ERR_PENDING,  // a hook posted VM work and is called again later (never on the wire: "internal")
  ERR_COUNT
} err_t;

typedef enum { SEV_ERROR = 0, SEV_WARNING = 1 } severity_t;

// One entry of a detail list: a validation problem (rule, node, port, param), a driver load problem (path, col) or a
// bus problem (rule = bus code). Fixed size so lists can live in pre-allocated arrays.
typedef struct {
  char     rule[16];
  uint8_t  severity;
  char     node[17];
  char     port[17];
  char     param[17];
  char     path[64];
  int16_t  col;  // 1-based column inside the expression or template at `path`, 0 = none
  char     msg[96];
} problem_t;

typedef struct {
  problem_t * items;
  uint16_t    cap;
  uint16_t    count;
  uint16_t    errors;
  uint16_t    warnings;
  uint16_t    dropped;  // entries that did not fit
} problems_t;

// Stable protocol code of an error ("bad_args", "nack", …). ERR_NO_MEMORY maps to "internal".
const char * errName( err_t t_err );

// True for the bus codes nack, bus and timeout.
bool errIsBus( err_t t_err );

// Prepares an empty list backed by caller-owned storage of t_cap entries.
void problemsInit( problems_t * t_list, problem_t * t_items, uint16_t t_cap );

// Removes all entries.
void problemsClear( problems_t * t_list );

// Appends an entry with a printf-style message. Returns the entry so the caller can fill node, port, param or path,
// or NULL when the list is full (the entry is then counted in `dropped`, errors and warnings are still counted) or
// t_list is NULL (nothing is recorded).
problem_t * problemsAdd( problems_t * t_list, severity_t t_sev, const char * t_rule, const char * t_fmt, ... )
  __attribute__( ( format( printf, 4, 5 ) ) );

// Same as problemsAdd with a va_list.
problem_t * problemsAddV( problems_t * t_list, severity_t t_sev, const char * t_rule, const char * t_fmt, va_list t_ap );

// Sets the location fields of an entry; NULL arguments leave a field empty. Safe to call with t_p == NULL.
void problemSetWhere( problem_t * t_p, const char * t_node, const char * t_port, const char * t_param );

// Sets the JSON pointer and column of an entry. Safe to call with t_p == NULL.
void problemSetPath( problem_t * t_p, const char * t_path, int t_col );

// True if the list contains at least one entry with the given rule id.
bool problemsHasRule( const problems_t * t_list, const char * t_rule );

// Bounded copy that always terminates the destination (t_size > 0).
void strCopy( char * t_dst, size_t t_size, const char * t_src );
