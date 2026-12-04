// kvstore.c – Package stores (M23 contract §2.5). Values sit packed in one 1 kB buffer per store; a set removes the old
// value and appends the new one. Writing a store serialises it under the lock and writes the file outside it, so a
// code block's cz_store_set never waits for flash.
#include "services/kvstore.h"

#include <stdio.h>
#include <string.h>

#include "base/codec.h"
#include "base/json.h"
#include "base/log.h"
#include "base/mem.h"
#include "caznic_driver.h"
#include "hal/hal.h"
#include "services/storage.h"

typedef struct {
  char     key[kKvKeyMax + 1];
  uint16_t off;
  uint16_t len;
} kv_entry_t;

struct kv_store {
  char       id[kKvIdMax + 1];  // "" for a scratch store
  uint8_t    refs;
  bool       scratch;
  bool       dirty;  // changed since it was read or written
  uint8_t    n;
  uint16_t   used;
  kv_entry_t e[kKvKeysMax];
  uint8_t    data[kKvBytesMax];
};

enum { kFileMax = 4 * kKvBytesMax };  // base64 of every value plus the keys and the JSON around them

static hal_mutex_t  m_lock;
static kv_store_t * m_stores[kKvStores];
static uint64_t     m_lastFlushUs;
static bool         m_frozen;  // a factory reset erased the storage: nothing is written until the reboot

bool kvstoreKeyValid( const char * t_key ) {

  size_t n = t_key ? strlen( t_key ) : 0;
  if ( n < 1 || n > kKvKeyMax ) {

    return false;
  }
  for ( size_t k = 0; k < n; ++k ) {

    char c = t_key[k];
    if ( !( ( c >= 'a' && c <= 'z' ) || ( c >= '0' && c <= '9' ) || '_' == c ) ) {

      return false;
    }
  }
  return true;
}

void kvstoreInit( void ) {

  if ( !m_lock ) {

    m_lock = halMutexCreate();
  }
  for ( int k = 0; k < kKvStores; ++k ) {

    memFree( m_stores[k] );
    m_stores[k] = NULL;
  }
  m_lastFlushUs = 0;
  m_frozen      = false;
}

void kvstoreFreeze( void ) { m_frozen = true; }

static int findEntry( const kv_store_t * t_s, const char * t_key ) {

  for ( int k = 0; k < t_s->n; ++k ) {

    if ( 0 == strcmp( t_s->e[k].key, t_key ) ) {

      return k;
    }
  }
  return -1;
}

static void dropEntry( kv_store_t * t_s, int t_k ) {

  kv_entry_t gone = t_s->e[t_k];
  memmove( t_s->data + gone.off, t_s->data + gone.off + gone.len, t_s->used - gone.off - gone.len );
  t_s->used = (uint16_t)( t_s->used - gone.len );
  memmove( &t_s->e[t_k], &t_s->e[t_k + 1], ( t_s->n - t_k - 1 ) * sizeof t_s->e[0] );
  t_s->n--;
  for ( int k = 0; k < t_s->n; ++k ) {

    if ( t_s->e[k].off > gone.off ) {

      t_s->e[k].off = (uint16_t)( t_s->e[k].off - gone.len );
    }
  }
}

// Stores a value; the caller holds the lock (or owns the store alone while loading it).
static int32_t put( kv_store_t * t_s, const char * t_key, const uint8_t * t_buf, uint32_t t_len ) {

  int    k   = findEntry( t_s, t_key );
  size_t old = k >= 0 ? t_s->e[k].len : 0;
  if ( t_len > kKvBytesMax || t_s->used - old + t_len > kKvBytesMax || ( k < 0 && t_s->n >= kKvKeysMax ) ) {

    return CZ_ERR_NOSPACE;
  }
  if ( k >= 0 ) {

    dropEntry( t_s, k );
  }
  kv_entry_t * e = &t_s->e[t_s->n++];
  snprintf( e->key, sizeof e->key, "%s", t_key );
  e->off = t_s->used;
  e->len = (uint16_t)t_len;
  if ( t_len ) {

    memcpy( t_s->data + e->off, t_buf, t_len );
  }
  t_s->used = (uint16_t)( t_s->used + t_len );
  return CZ_OK;
}

// Reads /kv/<id>.json into a fresh store; a missing or damaged file gives an empty one.
static void load( kv_store_t * t_s ) {

  char * text = NULL;
  size_t len  = 0;
  if ( ERR_OK != storageRead( kStorageKvDir, t_s->id, kFileMax, &text, &len ) ) {

    return;
  }
  cJSON * doc = jsonParse( text, len );
  memFree( text );
  if ( !cJSON_IsObject( doc ) ) {

    cJSON_Delete( doc );
    return;
  }
  const cJSON * item = NULL;
  uint8_t       buf[kKvBytesMax];
  cJSON_ArrayForEach( item, doc ) {

    size_t n = 0;
    if ( kvstoreKeyValid( item->string ) && cJSON_IsString( item ) &&
         codecBase64Decode( item->valuestring, strlen( item->valuestring ), buf, sizeof buf, &n ) ) {

      put( t_s, item->string, buf, (uint32_t)n );
    }
  }
  cJSON_Delete( doc );
}

static kv_store_t * newStore( const char * t_id, bool t_scratch ) {

  int free = -1;
  for ( int k = 0; k < kKvStores && free < 0; ++k ) {

    free = m_stores[k] ? -1 : k;
  }
  kv_store_t * s = free >= 0 ? memCalloc( sizeof *s, MEM_BIG ) : NULL;
  if ( !s ) {

    return NULL;
  }
  snprintf( s->id, sizeof s->id, "%s", t_id );
  s->scratch     = t_scratch;
  s->refs        = 1;
  m_stores[free] = s;
  return s;
}

static void flushAll( void );

static kv_store_t * openOnce( const char * t_id ) {

  halMutexLock( m_lock );
  for ( int k = 0; t_id && k < kKvStores; ++k ) {

    kv_store_t * s = m_stores[k];
    if ( s && !s->scratch && 0 == strcmp( s->id, t_id ) ) {

      s->refs++;
      halMutexUnlock( m_lock );
      return s;
    }
  }
  kv_store_t * s = newStore( t_id ? t_id : "", !t_id );
  if ( s && t_id ) {

    load( s );  // under the lock: a second open of the same id must not read the file twice
  }
  halMutexUnlock( m_lock );
  return s;
}

// Closed stores keep their slot until their changes are written (kvstoreStep, up to kKvFlushMs later): when no slot
// is left (a graph swapped for one with other packages), they are written now, which frees them, and the open tried
// again.
static kv_store_t * openOrFlush( const char * t_id ) {

  kv_store_t * s = openOnce( t_id );
  if ( !s ) {

    flushAll();
    s = openOnce( t_id );
  }
  return s;
}

kv_store_t * kvstoreOpen( const char * t_id ) {

  if ( !t_id || !t_id[0] || strlen( t_id ) > kKvIdMax ) {

    return NULL;
  }
  return openOrFlush( t_id );
}

kv_store_t * kvstoreOpenScratch( void ) { return openOrFlush( NULL ); }

static void release( int t_k ) {

  memFree( m_stores[t_k] );
  m_stores[t_k] = NULL;
}

void kvstoreClose( kv_store_t * t_s ) {

  if ( !t_s ) {

    return;
  }
  halMutexLock( m_lock );
  for ( int k = 0; k < kKvStores; ++k ) {

    if ( m_stores[k] == t_s ) {

      t_s->refs = t_s->refs ? (uint8_t)( t_s->refs - 1 ) : 0;
      if ( 0 == t_s->refs && ( t_s->scratch || !t_s->dirty ) ) {

        release( k );  // unchanged or scratch: nothing to write
      }
    }
  }
  halMutexUnlock( m_lock );
}

int32_t kvstoreGet( kv_store_t * t_s, const char * t_key, uint8_t * t_buf, uint32_t t_cap ) {

  if ( !t_s || !kvstoreKeyValid( t_key ) ) {

    return CZ_ERR_ARGS;
  }
  halMutexLock( m_lock );
  int     k = findEntry( t_s, t_key );
  int32_t r = k >= 0 ? t_s->e[k].len : CZ_ERR_NOT_FOUND;
  if ( k >= 0 && t_buf ) {

    memcpy( t_buf, t_s->data + t_s->e[k].off, t_cap < t_s->e[k].len ? t_cap : t_s->e[k].len );
  }
  halMutexUnlock( m_lock );
  return r;
}

int32_t kvstoreSet( kv_store_t * t_s, const char * t_key, const uint8_t * t_buf, uint32_t t_len ) {

  if ( !t_s || !kvstoreKeyValid( t_key ) || ( t_len && !t_buf ) ) {

    return CZ_ERR_ARGS;
  }
  halMutexLock( m_lock );
  int32_t r = put( t_s, t_key, t_buf, t_len );
  t_s->dirty |= CZ_OK == r;
  halMutexUnlock( m_lock );
  return r;
}

size_t kvstoreUsed( kv_store_t * t_s ) { return t_s ? t_s->used : 0; }

// {key: base64} of a store into a new block; the caller holds the lock.
static char * serialise( const kv_store_t * t_s, size_t * t_len ) {

  char * out = memAlloc( kFileMax, MEM_BIG );
  if ( !out ) {

    return NULL;
  }
  jbuf_t b;
  jbufInit( &b, out, kFileMax );
  jbufRaw( &b, "{" );
  char b64[kKvBytesMax * 4 / 3 + 8];
  for ( int k = 0; k < t_s->n; ++k ) {

    b64[codecBase64Encode( t_s->data + t_s->e[k].off, t_s->e[k].len, b64 )] = 0;
    jbufPrintf( &b, "%s\"%s\":\"%s\"", k ? "," : "", t_s->e[k].key, b64 );
  }
  jbufRaw( &b, "}" );
  *t_len = strlen( out );
  return out;
}

// Writes every changed store and frees the ones nobody uses any more.
static void flushAll( void ) {

  for ( int k = 0; k < kKvStores; ++k ) {

    halMutexLock( m_lock );
    kv_store_t * s    = m_stores[k];
    char *       text = NULL;
    size_t       len  = 0;
    char         id[kKvIdMax + 1];
    if ( s && !s->scratch && s->dirty && !m_frozen ) {

      text = serialise( s, &len );
      snprintf( id, sizeof id, "%s", s->id );
      s->dirty = !text;
    }
    halMutexUnlock( m_lock );
    if ( text ) {

      err_t err = storageWrite( kStorageKvDir, id, text, len );  // outside the lock: flash may take a while
      memFree( text );
      if ( ERR_OK != err ) {

        logWrite( HAL_LOG_WARN, "store of %s not written (%s)", id, errName( err ) );
      }
    }
    halMutexLock( m_lock );
    if ( m_stores[k] && 0 == m_stores[k]->refs && !m_stores[k]->dirty ) {

      release( k );
    }
    halMutexUnlock( m_lock );
  }
}

void kvstoreStep( uint64_t t_nowUs ) {

  if ( t_nowUs - m_lastFlushUs < (uint64_t)kKvFlushMs * 1000u ) {

    return;
  }
  m_lastFlushUs = t_nowUs;
  flushAll();
}

void kvstoreFlush( void ) { flushAll(); }

err_t kvstoreRemove( const char * t_id ) {

  halMutexLock( m_lock );
  for ( int k = 0; k < kKvStores; ++k ) {

    kv_store_t * s = m_stores[k];
    if ( s && !s->scratch && 0 == strcmp( s->id, t_id ) ) {

      s->n     = 0;
      s->used  = 0;
      s->dirty = false;
      if ( 0 == s->refs ) {

        release( k );
      }
    }
  }
  halMutexUnlock( m_lock );
  err_t err = storageRemove( kStorageKvDir, t_id );
  return ERR_NOT_FOUND == err ? ERR_OK : err;
}

int kvstoreCount( void ) {

  int n = 0;
  for ( int k = 0; k < kKvStores; ++k ) {

    n += m_stores[k] ? 1 : 0;
  }
  return n;
}
