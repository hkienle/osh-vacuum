// fake_i2c.c – Simulated Qwiic bus: address lookup with multiplexer channels, a transaction log, register-file and
// replay devices.
#include "fake_i2c.h"

#include <stdio.h>
#include <string.h>

#include "base/hexbytes.h"
#include "hal_host.h"

typedef struct {
  bool        used;
  bool        present;
  int8_t      muxCh;
  uint8_t     addr;
  fake_dev_fn fn;
  void *      ctx;
} fake_dev_t;

static fake_dev_t  m_devs[kFakeI2cDevices];
static uint8_t     m_muxAddr;
static uint8_t     m_muxMask;
static fake_xfer_t m_log[kFakeI2cLog];
static uint32_t    m_count;
static uint8_t     m_failAddr;  // fakeI2cFailNext
static err_t       m_failErr;

static fake_dev_t * find( int t_muxCh, uint8_t t_addr ) {

  for ( int k = 0; k < kFakeI2cDevices; ++k ) {

    if ( m_devs[k].used && m_devs[k].addr == t_addr && m_devs[k].muxCh == t_muxCh ) {

      return &m_devs[k];
    }
  }
  return NULL;
}

// The devices that see t_addr now: the main segment and every selected channel. Returns the count.
static int visible( uint8_t t_addr, fake_dev_t * t_out[5] ) {

  int          n = 0;
  fake_dev_t * d = find( -1, t_addr );
  if ( d && d->present ) {

    t_out[n++] = d;
  }
  for ( int ch = 0; ch < 4; ++ch ) {

    d = ( m_muxMask & ( 1u << ch ) ) ? find( ch, t_addr ) : NULL;
    if ( d && d->present ) {

      t_out[n++] = d;
    }
  }
  return n;
}

static void logXfer( uint8_t t_addr, int t_ch, const uint8_t * t_w, size_t t_wn, size_t t_rn, bool t_acked ) {

  fake_xfer_t * e = &m_log[m_count % kFakeI2cLog];
  memset( e, 0, sizeof *e );
  e->addr  = t_addr;
  e->muxCh = (int8_t)t_ch;
  e->wn    = (uint8_t)t_wn;
  e->rn    = (uint8_t)t_rn;
  e->acked = t_acked;
  if ( t_w ) memcpy( e->w, t_w, t_wn < sizeof e->w ? t_wn : sizeof e->w );  // a read-only transfer has no bytes
  m_count++;
}

static err_t busXfer( uint8_t t_addr, const uint8_t * t_w, size_t t_wn, uint8_t * t_r, size_t t_rn ) {

  if ( m_failErr && t_addr == m_failAddr ) {

    err_t err = m_failErr;
    m_failErr = ERR_OK;
    logXfer( t_addr, -1, t_w, t_wn, t_rn, false );
    return err;
  }
  if ( m_muxAddr && t_addr == m_muxAddr ) {

    if ( 1 == t_wn ) {

      m_muxMask = t_w[0] & 0x0F;
    }
    else if ( 1 == t_rn ) {

      t_r[0] = m_muxMask;
    }
    logXfer( t_addr, -1, t_w, t_wn, t_rn, true );
    return ERR_OK;
  }
  // Several devices at one address all acknowledge and drive SDA together: reads are wired-AND, as on a real bus.
  fake_dev_t * devs[5];
  int          n   = visible( t_addr, devs );
  err_t        err = n ? ERR_OK : ERR_NACK;
  uint8_t      mine[64];
  if ( n && t_rn ) {

    memset( t_r, 0xFF, t_rn );
  }
  for ( int k = 0; k < n; ++k ) {

    memset( mine, 0, sizeof mine );
    err_t e = devs[k]->fn( devs[k]->ctx, t_w, t_wn, mine, t_rn < sizeof mine ? t_rn : sizeof mine );
    err     = ERR_OK == e ? err : e;
    for ( size_t j = 0; j < t_rn && j < sizeof mine; ++j ) {

      t_r[j] &= mine[j];
    }
  }
  logXfer( t_addr, n ? devs[0]->muxCh : -1, t_w, t_wn, t_rn, ERR_OK == err );
  return err;
}

void fakeI2cReset( void ) {

  memset( m_devs, 0, sizeof m_devs );
  m_muxAddr = 0;
  m_muxMask = 0;
  m_failErr = ERR_OK;
  fakeI2cLogClear();
  halHostSetI2c( busXfer );
}

void fakeI2cSetMux( uint8_t t_addr ) {

  m_muxAddr = t_addr;
  m_muxMask = 0;
}

uint8_t fakeI2cMux( void ) { return m_muxAddr; }

bool fakeI2cAdd( int t_muxCh, uint8_t t_addr, fake_dev_fn t_fn, void * t_ctx ) {

  fake_dev_t * d = find( t_muxCh, t_addr );
  for ( int k = 0; !d && k < kFakeI2cDevices; ++k ) {

    d = m_devs[k].used ? NULL : &m_devs[k];
  }
  if ( d ) {

    *d = ( fake_dev_t ){ .used = true, .present = true, .muxCh = (int8_t)t_muxCh, .addr = t_addr, .fn = t_fn, .ctx = t_ctx };
  }
  return NULL != d;
}

void fakeI2cRemove( int t_muxCh, uint8_t t_addr ) {

  fake_dev_t * d = find( t_muxCh, t_addr );
  if ( d ) {

    memset( d, 0, sizeof *d );
  }
}

void fakeI2cSetPresent( int t_muxCh, uint8_t t_addr, bool t_present ) {

  fake_dev_t * d = find( t_muxCh, t_addr );
  if ( d ) {

    d->present = t_present;
  }
}

size_t fakeI2cLogCount( void ) { return m_count < kFakeI2cLog ? m_count : kFakeI2cLog; }

const fake_xfer_t * fakeI2cLogAt( size_t t_index ) {

  size_t first = m_count < kFakeI2cLog ? 0 : m_count - kFakeI2cLog;
  return t_index < fakeI2cLogCount() ? &m_log[( first + t_index ) % kFakeI2cLog] : NULL;
}

uint32_t fakeI2cXfers( void ) { return m_count; }

void fakeI2cLogClear( void ) {

  memset( m_log, 0, sizeof m_log );
  m_count = 0;
}

// ---------------------------------------------------------------- register file

err_t fakeRegsXfer( void * t_ctx, const uint8_t * t_w, size_t t_wn, uint8_t * t_r, size_t t_rn ) {

  fake_regs_t * d = t_ctx;
  if ( t_wn ) {

    d->ptr = t_w[0];
  }
  for ( size_t k = 1; k < t_wn; ++k ) {

    d->regs[d->ptr++] = t_w[k];
    d->writes++;
  }
  for ( size_t k = 0; k < t_rn; ++k ) {

    t_r[k] = d->regs[d->ptr++];
  }
  return ERR_OK;
}

// ---------------------------------------------------------------- replay

typedef struct {
  bool    write;
  bool    duplex;  // SPI "x": the next read line is what came back while it went out
  int     at;
  uint8_t bytes[128];
  uint8_t mask[128];
  size_t  n;
} line_t;

// I2C "w", "w@0C", "r", "r@0C"; SPI "w", "c", "d", "x" (writes) and "r"; UART "tx" (write) and "rx" (read).
static bool parseLine( const cJSON * t_line, line_t * t_out ) {

  const char * s  = cJSON_IsString( t_line ) ? t_line->valuestring : "";
  unsigned     at = 0;
  bool         two = ( 't' == s[0] || 'r' == s[0] ) && 'x' == s[1];
  t_out->write     = two ? 't' == s[0] : NULL != strchr( "wcdx", s[0] ) && s[0];
  t_out->duplex    = !two && 'x' == s[0];
  t_out->at        = -1;
  if ( !two && ( !s[0] || !strchr( "wrcdx", s[0] ) ) ) {

    return false;
  }
  s += two ? 2 : 1;
  if ( '@' == *s ) {

    if ( 1 != sscanf( s + 1, "%x", &at ) ) return false;
    t_out->at = (int)at;
    s += 1 + strspn( s + 1, "0123456789abcdefABCDEFx" );
  }
  return hexParse( s, t_out->bytes, t_out->write ? t_out->mask : NULL, sizeof t_out->bytes, &t_out->n );
}

// Next line of this replay's address after t_l (NULL at the end of the list).
static const cJSON * nextOwn( const fake_replay_t * t_r, const cJSON * t_l ) {

  for ( ; t_l; t_l = t_l->next ) {

    line_t l;
    if ( parseLine( t_l, &l ) && l.at == t_r->aux ) {

      return t_l;
    }
  }
  return NULL;
}

static void advance( fake_replay_t * t_r ) {

  const cJSON * n = t_r->cur ? nextOwn( t_r, t_r->cur->next ) : NULL;
  if ( !n ) {

    t_r->inPoll = true;
    n           = nextOwn( t_r, t_r->poll ? t_r->poll->child : NULL );
  }
  t_r->cur = n;
}

void fakeReplayInit( fake_replay_t * t_out, const cJSON * t_vector, int t_aux ) {

  memset( t_out, 0, sizeof *t_out );
  t_out->init   = cJSON_GetObjectItemCaseSensitive( t_vector, "init" );
  t_out->poll   = cJSON_GetObjectItemCaseSensitive( t_vector, "poll" );
  t_out->aux    = t_aux;
  t_out->inSide = -1;
  for ( int k = 0; k < 2; ++k ) {

    fake_side_t * s = &t_out->side[k];
    s->list         = cJSON_GetObjectItemCaseSensitive( t_vector, 0 == k ? "detect" : "write" );
    s->cur          = nextOwn( t_out, s->list ? s->list->child : NULL );
  }
  t_out->cur  = nextOwn( t_out, t_out->init ? t_out->init->child : NULL );
  if ( !t_out->cur ) {

    t_out->inPoll = true;
    t_out->cur    = nextOwn( t_out, t_out->poll ? t_out->poll->child : NULL );
  }
}

static bool matches( const line_t * t_l, const uint8_t * t_w, size_t t_wn ) {

  if ( !t_l->write || t_l->n != t_wn ) {

    return false;
  }
  for ( size_t k = 0; k < t_wn; ++k ) {

    if ( ( t_w[k] & t_l->mask[k] ) != ( t_l->bytes[k] & t_l->mask[k] ) ) return false;
  }
  return true;
}

// Moves the cursor just past the next write line equal to t_w (searching at most one full cycle); a write that
// matches no line (other parameters or inputs than recorded) leaves the cursor where it was.
static void syncWrite( fake_replay_t * t_r, const uint8_t * t_w, size_t t_wn ) {

  const cJSON * start  = t_r->cur;
  bool          inPoll = t_r->inPoll;
  int           lines  = cJSON_GetArraySize( t_r->init ) + cJSON_GetArraySize( t_r->poll ) + 1;
  for ( int k = 0; t_r->cur && k < lines; ++k ) {

    line_t l;
    bool   hit = parseLine( t_r->cur, &l ) && matches( &l, t_w, t_wn );
    advance( t_r );
    if ( hit ) {

      return;
    }
  }
  t_r->cur    = start;
  t_r->inPoll = inPoll;
}

// The write is the line the init/poll script expects next (a node in step is never served from a side script).
static bool atCursor( const fake_replay_t * t_r, const uint8_t * t_w, size_t t_wn ) {

  line_t l;
  return t_r->cur && parseLine( t_r->cur, &l ) && matches( &l, t_w, t_wn );
}

// Next line of a side script for this replay's address, wrapping to the first (NULL without lines).
static const cJSON * nextSide( const fake_replay_t * t_r, const fake_side_t * t_s, const cJSON * t_l ) {

  const cJSON * n = t_l ? nextOwn( t_r, t_l->next ) : NULL;
  return n ? n : nextOwn( t_r, t_s->list ? t_s->list->child : NULL );
}

// Looks the write up among a side script's lines (one full cycle from its cursor); true and the cursor just past it
// if found.
static bool syncSide( fake_replay_t * t_r, fake_side_t * t_s, const uint8_t * t_w, size_t t_wn ) {

  const cJSON * l = t_s->cur;
  for ( int k = cJSON_GetArraySize( t_s->list ); l && k > 0; --k ) {

    line_t line;
    bool   hit = parseLine( l, &line ) && matches( &line, t_w, t_wn );
    l          = nextSide( t_r, t_s, l );
    if ( hit ) {

      t_s->cur = l;
      return true;
    }
  }
  return false;
}

// The read line at the cursor of the script the last write belonged to.
static void answer( fake_replay_t * t_r, uint8_t * t_out, size_t t_n ) {

  line_t        l;
  fake_side_t * s  = t_r->inSide >= 0 ? &t_r->side[t_r->inSide] : NULL;
  const cJSON * at = s ? s->cur : t_r->cur;
  memset( t_out, 0, t_n );
  if ( at && parseLine( at, &l ) && !l.write ) {

    memcpy( t_out, l.bytes, l.n < t_n ? l.n : t_n );
    if ( s ) s->cur = nextSide( t_r, s, at );
    else advance( t_r );
  }
}

err_t fakeReplayXfer( void * t_ctx, const uint8_t * t_w, size_t t_wn, uint8_t * t_r, size_t t_rn ) {

  fake_replay_t * r = t_ctx;
  if ( t_wn ) {

    bool inStep = atCursor( r, t_w, t_wn );
    r->inSide   = -1;
    for ( int8_t k = 0; !inStep && k < 2 && r->inSide < 0; ++k ) {

      r->inSide = syncSide( r, &r->side[k], t_w, t_wn ) ? k : -1;
    }
    if ( r->inSide < 0 ) {

      syncWrite( r, t_w, t_wn );
    }
  }
  if ( t_rn ) {

    answer( r, t_r, t_rn );
  }
  return ERR_OK;
}

size_t fakeReplayRead( fake_replay_t * t_r, uint8_t * t_out, size_t t_max ) {

  line_t        l;
  const cJSON * at = t_r->inSide >= 0 ? t_r->side[t_r->inSide].cur : t_r->cur;
  if ( !at || !parseLine( at, &l ) || l.write ) {

    return 0;
  }
  size_t n = l.n < t_max ? l.n : t_max;
  answer( t_r, t_out, n );
  return n;
}

// True if some line of the vector is a write of exactly t_w (duplex: an "x" line) that a read line of t_rn bytes
// follows (t_rn 0: no condition).
static bool written( const fake_replay_t * t_r, const cJSON * t_list, const uint8_t * t_w, size_t t_wn, size_t t_rn, bool t_duplex ) {

  for ( const cJSON * it = t_list ? t_list->child : NULL; it; it = it->next ) {

    line_t l, next;
    if ( !parseLine( it, &l ) || l.at != t_r->aux || l.duplex != t_duplex || !matches( &l, t_w, t_wn ) ) {

      continue;
    }
    if ( !t_rn || ( it->next && parseLine( it->next, &next ) && !next.write && next.n == t_rn ) ) {

      return true;
    }
  }
  return false;
}

static bool knownWrite( const fake_replay_t * t_r, const uint8_t * t_w, size_t t_wn, size_t t_rn, bool t_duplex ) {

  return written( t_r, t_r->init, t_w, t_wn, t_rn, t_duplex ) || written( t_r, t_r->poll, t_w, t_wn, t_rn, t_duplex ) ||
         written( t_r, t_r->side[0].list, t_w, t_wn, t_rn, t_duplex ) ||
         written( t_r, t_r->side[1].list, t_w, t_wn, t_rn, t_duplex );
}

err_t fakeReplaySpi( void * t_ctx, const uint8_t * t_tx, uint8_t * t_rx, size_t t_n ) {

  uint8_t zeros[1] = { 0 };
  size_t  nz       = t_n;
  while ( nz && t_tx && 0 == t_tx[nz - 1] ) {

    nz--;
  }
  if ( t_tx && t_n <= 128 && knownWrite( t_ctx, t_tx, t_n, t_n, true ) ) {

    return fakeReplayXfer( t_ctx, t_tx, t_n, t_rx ? t_rx : zeros, t_rx ? t_n : 0 );  // full duplex
  }
  for ( size_t w = t_n; t_tx && w >= nz && w > 0 && w <= 128; --w ) {

    if ( knownWrite( t_ctx, t_tx, w, t_n - w, false ) ) {

      return fakeReplayXfer( t_ctx, t_tx, w, t_rx ? t_rx + w : NULL, t_rx ? t_n - w : 0 );  // write, then read
    }
  }
  if ( 0 == nz && t_rx ) {

    return fakeReplayXfer( t_ctx, NULL, 0, t_rx, t_n );  // a read alone
  }
  return ERR_OK;  // data the vector does not hold (pixels): taken without an answer
}

void fakeI2cFailNext( uint8_t t_addr, err_t t_err ) {

  m_failAddr = t_addr;
  m_failErr  = t_err;
}
