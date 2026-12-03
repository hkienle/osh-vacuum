// log.c – Device log: a ring of recent lines for `sys.log`, mirrored to halLog and announced as `log` events.
// Fixed storage; safe to call from any task (not from ISRs).
#include "base/log.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "base/err.h"
#include "base/events.h"

typedef struct {
  uint32_t ms;
  int8_t   level;
  char     text[kLogLineMax];
} log_line_t;

static log_line_t m_lines[kLogLines];
static size_t     m_next  = 0;
static size_t     m_count = 0;

static const char * const kLevels[] = { "error", "warn", "info", "debug" };

const char * logLevelName( hal_log_level_t t_level ) { return t_level <= HAL_LOG_DEBUG ? kLevels[t_level] : "info"; }

void logInit( void ) {

  halCriticalEnter();
  m_next  = 0;
  m_count = 0;
  halCriticalExit();
}

static void record( hal_log_level_t t_level, const char * t_text ) {

  halCriticalEnter();
  log_line_t * l = &m_lines[m_next];
  l->ms          = halNowMs();
  l->level       = (int8_t)t_level;
  strCopy( l->text, sizeof l->text, t_text );
  m_next = ( m_next + 1 ) % kLogLines;
  if ( m_count < kLogLines ) {

    m_count++;
  }
  halCriticalExit();
}

void logWrite( hal_log_level_t t_level, const char * t_fmt, ... ) {

  char    text[kLogLineMax];
  va_list ap;
  va_start( ap, t_fmt );
  vsnprintf( text, sizeof text, t_fmt, ap );
  va_end( ap );
  halLog( t_level, text );
  if ( HAL_LOG_DEBUG == t_level ) {

    return;
  }
  record( t_level, text );
  event_t e;
  memset( &e, 0, sizeof e );
  e.kind = EVT_LOG;
  strCopy( e.a, sizeof e.a, logLevelName( t_level ) );
  strCopy( e.msg, sizeof e.msg, text );
  eventsPostFull( &e );
}

int logLine( size_t t_index, char * t_out, size_t t_size, uint32_t * t_ms ) {

  int level = -1;
  halCriticalEnter();
  if ( t_index < m_count ) {

    const log_line_t * l = &m_lines[( m_next + kLogLines - 1 - t_index ) % kLogLines];
    strCopy( t_out, t_size, l->text );
    *t_ms = l->ms;
    level = l->level;
  }
  halCriticalExit();
  return level;
}

size_t logCount( void ) { return m_count; }
