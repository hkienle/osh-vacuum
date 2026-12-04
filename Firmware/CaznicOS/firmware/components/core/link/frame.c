// frame.c – RX byte rings filled by the transports (any task, short critical sections) and drained into lines by the
// link task; TX line rings per priority and a single value-frame slot per link, flushed whole line by whole line.
#include "link/frame.h"

#include <string.h>

#include "base/mem.h"
#include "caznic/core.h"
#include "caznic/limits.h"

enum {
  kRxRing  = 4096,
  kRespQ   = 8192,
  kEvtQ    = 4096,
  kSysQ    = 4096,
};

static const uint32_t kQueueSize[FRAME_VAL] = { kRespQ, kEvtQ, kSysQ };

typedef struct {
  uint8_t *         rx;
  volatile uint32_t rxHead;  // written by linkRxBytes
  volatile uint32_t rxTail;  // written by the link task
  char *            line;    // line being assembled
  uint16_t          lineLen;
  bool              skipping;  // the current line was too long: discard up to the next newline
  uint8_t *         q[FRAME_VAL];
  uint32_t          qHead[FRAME_VAL];
  uint32_t          qTail[FRAME_VAL];
  char *            val;
  uint16_t          valLen;  // 0 = slot free
  char *            cur;     // the line being written to the transport
  uint16_t          curLen;
  uint16_t          curOff;
} link_io_t;

static link_io_t m_io[LINK_COUNT];
static uint32_t  m_dropped;
static uint32_t  m_rxLost;

static void freeLink( link_io_t * t_io ) {

  memFree( t_io->rx );
  memFree( t_io->line );
  memFree( t_io->val );
  memFree( t_io->cur );
  for ( int p = 0; p < FRAME_VAL; ++p ) {

    memFree( t_io->q[p] );
  }
  memset( t_io, 0, sizeof *t_io );
}

bool frameInit( void ) {

  bool ok = true;
  for ( int l = 0; l < LINK_COUNT; ++l ) {

    link_io_t * io = &m_io[l];
    freeLink( io );
    io->rx   = memAlloc( kRxRing, MEM_BIG );
    io->line = memAlloc( kLineMax, MEM_BIG );
    io->val  = memAlloc( kLineMax, MEM_BIG );
    io->cur  = memAlloc( kLineMax, MEM_BIG );
    ok       = ok && io->rx && io->line && io->val && io->cur;
    for ( int p = 0; p < FRAME_VAL; ++p ) {

      io->q[p] = memAlloc( kQueueSize[p], MEM_BIG );
      ok       = ok && io->q[p];
    }
  }
  m_dropped = 0;
  m_rxLost  = 0;
  return ok;
}

void frameShutdown( void ) {

  for ( int l = 0; l < LINK_COUNT; ++l ) {

    freeLink( &m_io[l] );
  }
}

// ---------------------------------------------------------------- RX

void linkRxBytes( hal_link_t t_link, const uint8_t * t_buf, size_t t_n ) {

  if ( t_link >= LINK_COUNT || !m_io[t_link].rx ) {

    return;
  }
  link_io_t * io = &m_io[t_link];
  halCriticalEnter();
  uint32_t space = kRxRing - ( io->rxHead - io->rxTail );
  size_t   n     = t_n < space ? t_n : space;
  for ( size_t k = 0; k < n; ++k ) {

    io->rx[( io->rxHead + k ) % kRxRing] = t_buf[k];
  }
  io->rxHead += (uint32_t)n;
  m_rxLost += (uint32_t)( t_n - n );
  halCriticalExit();
}

// Feeds one byte into the line being assembled; returns true when a request line is complete.
static bool takeByte( link_io_t * t_io, uint8_t t_b, size_t t_cap, bool * t_overlong ) {

  if ( '\n' == t_b ) {

    bool line = !t_io->skipping && t_io->lineLen && '{' == t_io->line[0];
    if ( t_io->skipping && '{' == t_io->line[0] ) {

      *t_overlong = true;
    }
    t_io->skipping = false;
    return line;
  }
  if ( t_io->skipping ) {

    return false;
  }
  if ( t_io->lineLen + 1u >= t_cap || t_io->lineLen + 1u >= kLineMax ) {

    t_io->skipping = true;  // line[0] keeps the first byte to tell requests from bootloader noise
    return false;
  }
  t_io->line[t_io->lineLen++] = (char)t_b;
  return false;
}

size_t frameRxLine( hal_link_t t_link, char * t_out, size_t t_cap, bool * t_overlong ) {

  link_io_t * io = &m_io[t_link];
  *t_overlong    = false;
  if ( !io->rx ) {

    return 0;
  }
  halCriticalEnter();
  uint32_t head = io->rxHead;
  halCriticalExit();
  uint32_t tail = io->rxTail;
  size_t   len  = 0;
  while ( tail != head && !*t_overlong ) {

    uint8_t b = io->rx[tail % kRxRing];
    tail++;
    if ( takeByte( io, b, t_cap, t_overlong ) ) {

      len = io->lineLen;
      while ( len && '\r' == io->line[len - 1] ) {

        len--;
      }
      memcpy( t_out, io->line, len );
      t_out[len] = 0;
      break;
    }
    if ( '\n' == b ) {

      io->lineLen = 0;
    }
  }
  if ( len || *t_overlong ) {

    io->lineLen = 0;
  }
  halCriticalEnter();
  io->rxTail = tail;
  halCriticalExit();
  return len;
}

// ---------------------------------------------------------------- TX

static bool ringPush( link_io_t * t_io, int t_p, const char * t_line, size_t t_len ) {

  uint32_t size = kQueueSize[t_p];
  if ( t_len + 1 > size - ( t_io->qHead[t_p] - t_io->qTail[t_p] ) ) {

    return false;
  }
  for ( size_t k = 0; k < t_len; ++k ) {

    t_io->q[t_p][( t_io->qHead[t_p] + k ) % size] = (uint8_t)t_line[k];
  }
  t_io->q[t_p][( t_io->qHead[t_p] + t_len ) % size] = '\n';
  t_io->qHead[t_p] += (uint32_t)t_len + 1;
  return true;
}

// Moves the next line of queue t_p into the current-output buffer.
static bool ringPop( link_io_t * t_io, int t_p ) {

  uint32_t size = kQueueSize[t_p];
  uint16_t n    = 0;
  while ( t_io->qTail[t_p] != t_io->qHead[t_p] ) {

    char c = (char)t_io->q[t_p][t_io->qTail[t_p] % size];
    t_io->qTail[t_p]++;
    if ( n < kLineMax ) {

      t_io->cur[n++] = c;
    }
    if ( '\n' == c ) {

      break;
    }
  }
  t_io->curLen = n;
  t_io->curOff = 0;
  return n > 0;
}

bool frameSend( hal_link_t t_link, frame_prio_t t_prio, const char * t_line, size_t t_len ) {

  if ( t_link >= LINK_COUNT || !m_io[t_link].cur || t_len + 1 > kLineMax ) {

    m_dropped++;
    return false;
  }
  link_io_t * io = &m_io[t_link];
  if ( FRAME_VAL == t_prio ) {

    if ( io->valLen ) {

      return false;  // the previous one has not left: drop, never queue (PLAN §6.1)
    }
    memcpy( io->val, t_line, t_len );
    io->val[t_len] = '\n';
    io->valLen     = (uint16_t)( t_len + 1 );
    return true;
  }
  if ( !ringPush( io, t_prio, t_line, t_len ) ) {

    m_dropped++;
    return false;
  }
  return true;
}

static bool nextLine( link_io_t * t_io ) {

  for ( int p = 0; p < FRAME_VAL; ++p ) {

    if ( t_io->qTail[p] != t_io->qHead[p] ) {

      return ringPop( t_io, p );
    }
  }
  if ( !t_io->valLen ) {

    return false;
  }
  memcpy( t_io->cur, t_io->val, t_io->valLen );
  t_io->curLen = t_io->valLen;
  t_io->curOff = 0;
  t_io->valLen = 0;
  return true;
}

static void dropOutput( link_io_t * t_io ) {

  for ( int p = 0; p < FRAME_VAL; ++p ) {

    t_io->qTail[p] = t_io->qHead[p];
  }
  t_io->valLen = 0;
  t_io->curLen = 0;
  t_io->curOff = 0;
}

static void flushLink( hal_link_t t_link ) {

  link_io_t * io = &m_io[t_link];
  if ( !halLinkConnected( t_link ) ) {

    dropOutput( io );
    return;
  }
  for ( ;; ) {

    if ( io->curOff < io->curLen ) {

      size_t n = halLinkWrite( t_link, (const uint8_t *)io->cur + io->curOff, io->curLen - io->curOff );
      io->curOff += (uint16_t)n;
      if ( io->curOff < io->curLen ) {

        return;  // the transport is full; continue this line next time
      }
    }
    if ( !nextLine( io ) ) {

      return;
    }
  }
}

void frameFlush( void ) {

  for ( int l = 0; l < LINK_COUNT; ++l ) {

    if ( m_io[l].cur ) {

      flushLink( (hal_link_t)l );
    }
  }
}

static bool linkIdle( const link_io_t * t_io ) {

  bool idle = t_io->curOff >= t_io->curLen && !t_io->valLen;
  for ( int p = 0; p < FRAME_VAL; ++p ) {

    idle = idle && t_io->qTail[p] == t_io->qHead[p];
  }
  return idle;
}

bool frameIdle( void ) {

  for ( int l = 0; l < LINK_COUNT; ++l ) {

    if ( m_io[l].cur && halLinkConnected( (hal_link_t)l ) && !linkIdle( &m_io[l] ) ) {

      return false;
    }
  }
  return true;
}

bool frameValBusy( hal_link_t t_link ) { return m_io[t_link].valLen > 0; }

void frameReset( hal_link_t t_link ) {

  link_io_t * io = &m_io[t_link];
  dropOutput( io );
  halCriticalEnter();
  io->rxTail = io->rxHead;
  halCriticalExit();
  io->lineLen  = 0;
  io->skipping = false;
}

uint32_t frameDropped( void ) { return m_dropped; }

uint32_t frameRxLost( void ) { return m_rxLost; }
