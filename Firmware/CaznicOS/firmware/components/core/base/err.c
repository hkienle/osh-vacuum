// err.c – Error codes of the core and the problem list that carries error details to the user.
// The code strings are part of the protocol (PLAN §6.4); never rename one.
#include "base/err.h"

#include <stdio.h>
#include <string.h>

static const char * const kNames[ERR_COUNT] = {
  [ERR_OK] = "ok",
  [ERR_BAD_JSON] = "bad_json",
  [ERR_UNKNOWN_CMD] = "unknown_cmd",
  [ERR_BAD_ARGS] = "bad_args",
  [ERR_BUSY] = "busy",
  [ERR_NOT_FOUND] = "not_found",
  [ERR_EXISTS] = "exists",
  [ERR_IN_USE] = "in_use",
  [ERR_TOO_LARGE] = "too_large",
  [ERR_CRC] = "crc",
  [ERR_EXPIRED] = "expired",
  [ERR_INVALID_GRAPH] = "invalid_graph",
  [ERR_INVALID_DRIVER] = "invalid_driver",
  [ERR_I2C] = "i2c",
  [ERR_REFUSED] = "refused",
  [ERR_STORAGE] = "storage",
  [ERR_UNSUPPORTED] = "unsupported",
  [ERR_INTERNAL] = "internal",
  [ERR_NO_MEMORY] = "internal",
  [ERR_NACK] = "nack",
  [ERR_BUS] = "bus",
  [ERR_TIMEOUT] = "timeout",
  [ERR_CHECK] = "check",
  [ERR_RANGE] = "range",
  [ERR_BUDGET] = "budget",
  [ERR_TRAP] = "trap",
  [ERR_PENDING] = "internal",
};

const char * errName( err_t t_err ) {

  if ( t_err < 0 || t_err >= ERR_COUNT ) {

    return "internal";
  }
  return kNames[t_err];
}

bool errIsBus( err_t t_err ) { return ERR_NACK == t_err || ERR_BUS == t_err || ERR_TIMEOUT == t_err; }

void strCopy( char * t_dst, size_t t_size, const char * t_src ) {

  if ( 0 == t_size ) {

    return;
  }
  size_t n = t_src ? strlen( t_src ) : 0;
  if ( n >= t_size ) {

    n = t_size - 1;
  }
  if ( n ) {

    memcpy( t_dst, t_src, n );
  }
  t_dst[n] = 0;
}

void problemsInit( problems_t * t_list, problem_t * t_items, uint16_t t_cap ) {

  t_list->items = t_items;
  t_list->cap   = t_cap;
  problemsClear( t_list );
}

void problemsClear( problems_t * t_list ) {

  t_list->count    = 0;
  t_list->errors   = 0;
  t_list->warnings = 0;
  t_list->dropped  = 0;
}

problem_t * problemsAddV( problems_t * t_list, severity_t t_sev, const char * t_rule, const char * t_fmt, va_list t_ap ) {

  if ( !t_list ) {

    return NULL;  // the caller does not want details
  }
  if ( SEV_ERROR == t_sev ) {

    t_list->errors++;
  }
  else {

    t_list->warnings++;
  }
  if ( t_list->count >= t_list->cap ) {

    t_list->dropped++;
    return NULL;
  }
  problem_t * p = &t_list->items[t_list->count++];
  memset( p, 0, sizeof *p );
  p->severity = (uint8_t)t_sev;
  strCopy( p->rule, sizeof p->rule, t_rule );
  vsnprintf( p->msg, sizeof p->msg, t_fmt, t_ap );
  return p;
}

problem_t * problemsAdd( problems_t * t_list, severity_t t_sev, const char * t_rule, const char * t_fmt, ... ) {

  va_list ap;
  va_start( ap, t_fmt );
  problem_t * p = problemsAddV( t_list, t_sev, t_rule, t_fmt, ap );
  va_end( ap );
  return p;
}

void problemSetWhere( problem_t * t_p, const char * t_node, const char * t_port, const char * t_param ) {

  if ( !t_p ) {

    return;
  }
  strCopy( t_p->node, sizeof t_p->node, t_node );
  strCopy( t_p->port, sizeof t_p->port, t_port );
  strCopy( t_p->param, sizeof t_p->param, t_param );
}

void problemSetPath( problem_t * t_p, const char * t_path, int t_col ) {

  if ( !t_p ) {

    return;
  }
  strCopy( t_p->path, sizeof t_p->path, t_path );
  t_p->col = (int16_t)t_col;
}

bool problemsHasRule( const problems_t * t_list, const char * t_rule ) {

  for ( uint16_t k = 0; k < t_list->count; ++k ) {

    if ( 0 == strcmp( t_list->items[k].rule, t_rule ) ) {

      return true;
    }
  }
  return false;
}
