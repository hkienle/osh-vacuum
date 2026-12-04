// remember.c – Values kept through power-off (see remember.h).
#include "services/remember.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "caznic/limits.h"

enum { kKeyMax = 32 + 1 + kIdMax };  // "<config>.<node>"

typedef struct {
  char  key[kKeyMax + 1];
  float v;
} entry_t;

static entry_t  m_entries[kRememberMax];
static uint8_t  m_count;
static bool     m_changed;
static bool     m_frozen;

static void keyOf( char * t_out, const char * t_cfg, const char * t_node ) {

  snprintf( t_out, kKeyMax + 1, "%s.%s", t_cfg ? t_cfg : "", t_node ? t_node : "" );
}

static int find( const char * t_key ) {

  for ( uint8_t k = 0; k < m_count; ++k ) {

    if ( 0 == strcmp( m_entries[k].key, t_key ) ) {

      return k;
    }
  }
  return -1;
}

static void removeAt( int t_k ) {

  memmove( &m_entries[t_k], &m_entries[t_k + 1], ( m_count - t_k - 1 ) * sizeof m_entries[0] );
  m_count--;
}

void rememberInit( void ) {

  m_count   = 0;
  m_changed = false;
  m_frozen  = false;
}

void rememberLoad( const cJSON * t_stored ) {

  rememberInit();
  const cJSON * it;
  cJSON_ArrayForEach( it, t_stored ) {

    if ( m_count < kRememberMax && cJSON_IsNumber( it ) && it->string && strlen( it->string ) <= kKeyMax ) {

      snprintf( m_entries[m_count].key, sizeof m_entries[0].key, "%s", it->string );
      m_entries[m_count++].v = (float)it->valuedouble;
    }
  }
}

bool rememberGet( const char * t_cfg, const char * t_node, float * t_out ) {

  char key[kKeyMax + 1];
  keyOf( key, t_cfg, t_node );
  int k = find( key );
  if ( k < 0 ) {

    return false;
  }
  *t_out = m_entries[k].v;
  return true;
}

bool rememberPut( const char * t_cfg, const char * t_node, float t_v ) {

  if ( !isfinite( t_v ) ) {

    return true;  // nothing to keep
  }
  char key[kKeyMax + 1];
  keyOf( key, t_cfg, t_node );
  int k = find( key );
  if ( k < 0 ) {

    if ( m_count >= kRememberMax ) {

      return false;
    }
    k = m_count++;
    snprintf( m_entries[k].key, sizeof m_entries[0].key, "%s", key );
    m_entries[k].v = NAN;
  }
  if ( m_entries[k].v != t_v ) {

    m_entries[k].v = t_v;
    m_changed      = true;
  }
  return true;
}

void rememberRename( const char * t_from, const char * t_to ) {

  if ( t_to && 0 == strcmp( t_from, t_to ) ) {

    return;
  }
  if ( t_to ) {

    rememberRename( t_to, NULL );  // values left from an older configuration of that name
  }
  size_t len = strlen( t_from );
  for ( int k = (int)m_count - 1; k >= 0; --k ) {

    if ( 0 != strncmp( m_entries[k].key, t_from, len ) || '.' != m_entries[k].key[len] ) {

      continue;
    }
    m_changed = true;
    if ( !t_to ) {

      removeAt( k );
      continue;
    }
    char node[kIdMax + 1];
    snprintf( node, sizeof node, "%s", m_entries[k].key + len + 1 );
    keyOf( m_entries[k].key, t_to, node );
  }
}

void rememberPrune( bool ( *t_keep )( const char * t_cfg, const char * t_node, void * t_ctx ), void * t_ctx ) {

  for ( int k = (int)m_count - 1; k >= 0; --k ) {

    char         cfg[kKeyMax + 1];
    const char * dot = strchr( m_entries[k].key, '.' );  // configuration and node ids have no dots
    size_t       len = dot ? (size_t)( dot - m_entries[k].key ) : 0;
    memcpy( cfg, m_entries[k].key, len );
    cfg[len] = 0;
    if ( !dot || !t_keep( cfg, dot + 1, t_ctx ) ) {

      removeAt( k );
      m_changed = true;
    }
  }
}

bool rememberChanged( void ) { return m_changed && !m_frozen; }

cJSON * rememberTake( void ) {

  cJSON * root = cJSON_CreateObject();
  for ( uint8_t k = 0; root && k < m_count; ++k ) {

    cJSON_AddNumberToObject( root, m_entries[k].key, m_entries[k].v );
  }
  m_changed = !root;
  return root;
}

void rememberUnstored( void ) { m_changed = true; }

void rememberFreeze( void ) { m_frozen = true; }
