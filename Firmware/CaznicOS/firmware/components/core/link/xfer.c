// xfer.c – The two transfer slots. A slot is either an upload (filled in order, checked by CRC when taken) or a
// download (read in any order). When a slot is needed, finished downloads and then the least recently used download
// make room; unfinished uploads are never evicted.
#include "link/xfer.h"

#include <stdlib.h>
#include <string.h>

#include "base/codec.h"
#include "base/mem.h"
#include "caznic/limits.h"
#include "driver/drv_registry.h"
#include "hal/hal.h"
#include "services/storage.h"

typedef struct {
  uint32_t x;  // handle, 0 = free
  bool     upload;
  bool     done;  // download: the last chunk was read
  char *   buf;
  size_t   size;
  size_t   filled;  // upload: bytes received
  uint32_t crc;
  uint32_t lastMs;
} slot_t;

static slot_t   m_slots[kXferSlots];
static uint32_t m_nextX = 1;

// The last module a command consumed (one entry, PSRAM): a repeated drv.test of the same module skips the upload.
static struct {
  uint8_t * buf;
  size_t    len;
  uint32_t  crc;
  char      sha256[kSha256Hex + 1];
} m_cache;

static void freeSlot( slot_t * t_s ) {

  memFree( t_s->buf );
  memset( t_s, 0, sizeof *t_s );
}

void xferInit( void ) {

  xferShutdown();
}

void xferShutdown( void ) {

  for ( int k = 0; k < kXferSlots; ++k ) {

    freeSlot( &m_slots[k] );
  }
  memFree( m_cache.buf );
  memset( &m_cache, 0, sizeof m_cache );
}

void xferCacheKeep( const uint8_t * t_buf, size_t t_len ) {

  uint8_t * copy = memAlloc( t_len + 1, MEM_BIG );
  memFree( m_cache.buf );
  memset( &m_cache, 0, sizeof m_cache );
  if ( copy ) {

    memcpy( copy, t_buf, t_len );
    m_cache.buf = copy;
    m_cache.len = t_len;
    m_cache.crc = codecCrc32( 0, t_buf, t_len );
    codecSha256Hex( t_buf, t_len, m_cache.sha256 );
  }
}

// An installed module with this hash, size and CRC read into t_buf (t_size bytes).
static bool fromInstalled( const char * t_sha, size_t t_size, uint32_t t_crc, char * t_buf ) {

  for ( size_t k = 0; k < drvRegistryCount(); ++k ) {

    const drv_record_t * r = drvRegistryAt( k );
    const drv_model_t *  m = r->code == DRV_CODE_WASM ? drvRegistryModel( r->id ) : NULL;
    uint8_t *            file = NULL;
    size_t               len  = 0;
    if ( !m || r->bytes != t_size || 0 != strcmp( m->sha256, t_sha ) ||
         ERR_OK != storageReadBin( kStorageDrvDir, r->id, ".wasm", t_size, &file, &len ) ) {

      continue;
    }
    bool same = len == t_size && codecCrc32( 0, file, len ) == t_crc;
    if ( same ) {

      memcpy( t_buf, file, len );
    }
    memFree( file );
    if ( same ) {

      return true;
    }
  }
  return false;
}

// Fills a new upload slot from a source that holds the same bytes; the hash alone is not trusted: size and CRC too.
static bool fillHave( slot_t * t_s, const char * t_sha ) {

  if ( m_cache.buf && 0 == strcmp( m_cache.sha256, t_sha ) && m_cache.len == t_s->size && m_cache.crc == t_s->crc ) {

    memcpy( t_s->buf, m_cache.buf, m_cache.len );
  }
  else if ( !fromInstalled( t_sha, t_s->size, t_s->crc, t_s->buf ) ) {

    return false;
  }
  t_s->filled = t_s->size;
  return true;
}

// A free slot, or one made free by evicting a download. NULL when only unfinished uploads remain.
static slot_t * claimSlot( void ) {

  slot_t * victim = NULL;
  for ( int k = 0; k < kXferSlots; ++k ) {

    slot_t * s = &m_slots[k];
    if ( !s->x ) {

      return s;
    }
    bool better = !victim || ( s->done && !victim->done ) || ( s->done == victim->done && s->lastMs < victim->lastMs );
    victim      = !s->upload && better ? s : victim;
  }
  if ( victim ) {

    freeSlot( victim );
  }
  return victim;
}

static slot_t * findSlot( uint32_t t_x, err_t * t_err ) {

  for ( int k = 0; k < kXferSlots; ++k ) {

    if ( t_x && m_slots[k].x == t_x ) {

      m_slots[k].lastMs = halNowMs();
      return &m_slots[k];
    }
  }
  *t_err = t_x && t_x < m_nextX ? ERR_EXPIRED : ERR_NOT_FOUND;  // known handles expired or were used
  return NULL;
}

err_t xferPut( size_t t_size, uint32_t t_crc, uint32_t * t_x ) {

  if ( t_size > kXferUploadMax ) {

    return ERR_TOO_LARGE;
  }
  slot_t * s = claimSlot();
  if ( !s ) {

    return ERR_BUSY;
  }
  s->buf = memAlloc( t_size + 1, MEM_BIG );
  if ( !s->buf ) {

    return ERR_NO_MEMORY;
  }
  s->x      = m_nextX++;
  s->upload = true;
  s->size   = t_size;
  s->crc    = t_crc;
  s->lastMs = halNowMs();
  *t_x      = s->x;
  return ERR_OK;
}

err_t xferPutHave( size_t t_size, uint32_t t_crc, const char * t_sha256, uint32_t * t_x, bool * t_have ) {

  err_t err = xferPut( t_size, t_crc, t_x );
  *t_have   = false;
  for ( int k = 0; ERR_OK == err && t_sha256 && k < kXferSlots; ++k ) {

    if ( m_slots[k].x == *t_x ) {

      *t_have = fillHave( &m_slots[k], t_sha256 );
    }
  }
  return err;
}

err_t xferData( uint32_t t_x, size_t t_off, const char * t_b64, size_t * t_next ) {

  err_t    err = ERR_OK;
  slot_t * s   = findSlot( t_x, &err );
  if ( !s || !s->upload ) {

    return s ? ERR_BAD_ARGS : err;
  }
  uint8_t chunk[kXferChunk];
  size_t  n = 0;
  if ( t_off != s->filled || !codecBase64Decode( t_b64, strlen( t_b64 ), chunk, sizeof chunk, &n ) ) {

    return ERR_BAD_ARGS;
  }
  if ( n > s->size - s->filled ) {

    return ERR_TOO_LARGE;
  }
  memcpy( s->buf + s->filled, chunk, n );
  s->filled += n;
  *t_next = s->filled;
  return ERR_OK;
}

err_t xferTake( uint32_t t_x, char ** t_text, size_t * t_len ) {

  err_t    err = ERR_OK;
  slot_t * s   = findSlot( t_x, &err );
  if ( !s || !s->upload || s->filled != s->size ) {

    return s ? ERR_BAD_ARGS : err;
  }
  bool good = codecCrc32( 0, s->buf, s->size ) == s->crc;
  if ( good ) {

    s->buf[s->size] = 0;
    *t_text         = s->buf;
    *t_len          = s->size;
    s->buf          = NULL;
  }
  freeSlot( s );  // a damaged upload is gone too: the app sends it again
  return good ? ERR_OK : ERR_CRC;
}

err_t xferTakeMax( uint32_t t_x, size_t t_max, char ** t_text, size_t * t_len ) {

  err_t    err = ERR_OK;
  slot_t * s   = findSlot( t_x, &err );
  if ( s && s->upload && s->size > t_max ) {

    freeSlot( s );  // as a damaged upload: gone, the command says why
    return ERR_TOO_LARGE;
  }
  return xferTake( t_x, t_text, t_len );
}

err_t xferOffer( char * t_text, size_t t_len, uint32_t * t_x, uint32_t * t_crc ) {

  slot_t * s = t_len <= kXferDownloadMax ? claimSlot() : NULL;
  if ( !s ) {

    memFree( t_text );
    return t_len > kXferDownloadMax ? ERR_TOO_LARGE : ERR_BUSY;
  }
  s->x      = m_nextX++;
  s->buf    = t_text;
  s->size   = t_len;
  s->crc    = codecCrc32( 0, t_text, t_len );
  s->lastMs = halNowMs();
  *t_x      = s->x;
  *t_crc    = s->crc;
  return ERR_OK;
}

err_t xferRead( uint32_t t_x, size_t t_off, char * t_out, size_t * t_next, bool * t_done ) {

  err_t    err = ERR_OK;
  slot_t * s   = findSlot( t_x, &err );
  if ( !s || s->upload || t_off > s->size ) {

    return s ? ERR_BAD_ARGS : err;
  }
  size_t n = s->size - t_off < kXferChunk ? s->size - t_off : kXferChunk;
  t_out[codecBase64Encode( (const uint8_t *)s->buf + t_off, n, t_out )] = 0;
  *t_next = t_off + n;
  *t_done = *t_next >= s->size;
  s->done = s->done || *t_done;
  return ERR_OK;
}

err_t xferDrop( uint32_t t_x ) {

  err_t    err = ERR_OK;
  slot_t * s   = findSlot( t_x, &err );
  if ( !s ) {

    return err;
  }
  freeSlot( s );
  return ERR_OK;
}

void xferStep( void ) {

  uint32_t now = halNowMs();
  for ( int k = 0; k < kXferSlots; ++k ) {

    if ( m_slots[k].x && now - m_slots[k].lastMs > kXferTtlMs ) {

      freeSlot( &m_slots[k] );
    }
  }
}

bool xferHandleArg( const cJSON * t_args, uint32_t * t_x ) {

  return xferHandleValue( cJSON_GetObjectItemCaseSensitive( t_args, "x" ), t_x );
}

bool xferHandleValue( const cJSON * t_v, uint32_t * t_x ) {

  const cJSON * x = t_v;
  char *        end;
  if ( cJSON_IsNumber( x ) && x->valuedouble >= 1 && x->valuedouble <= 4294967295.0 ) {

    *t_x = (uint32_t)x->valuedouble;
    return true;
  }
  if ( cJSON_IsString( x ) && x->valuestring[0] ) {

    unsigned long v = strtoul( x->valuestring, &end, 10 );
    *t_x            = (uint32_t)v;
    return !*end && v >= 1 && v <= 0xFFFFFFFFul;
  }
  return false;
}

err_t xferOfferInto( cJSON * t_obj, char * t_text, size_t t_len ) {

  uint32_t x, crc;
  err_t    err = xferOffer( t_text, t_len, &x, &crc );
  if ( ERR_OK == err ) {

    char hex[9];
    codecCrc32Hex( crc, hex );
    cJSON_AddNumberToObject( t_obj, "x", x );
    cJSON_AddNumberToObject( t_obj, "size", (double)t_len );
    cJSON_AddStringToObject( t_obj, "crc", hex );
  }
  return err;
}
