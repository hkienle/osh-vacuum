// uartport.c – The J40 UART. Receiving polls the port's buffer once per millisecond: modules on it are
// request/response devices at a few hundred bytes per second at most. uartportAvailable moves waiting bytes into a
// small look-ahead buffer (the HAL cannot count them); every read takes from it first.
#include "services/uartport.h"

#include <string.h>

#include "base/log.h"
#include "hal/hal.h"

static hal_mutex_t    m_lock;
static bool           m_open;
static uartport_cfg_t m_cfg;
static uint8_t        m_ahead[kUartAheadMax];  // received bytes counted by uartportAvailable, not read yet
static size_t         m_aheadN;

void uartportInit( void ) {

  if ( !m_lock ) {

    m_lock = halMutexCreate();
  }
  m_open   = false;  // at boot the console has the pads (and the simulator's reboot resets the host port)
  m_aheadN = 0;
  memset( &m_cfg, 0, sizeof m_cfg );
}

bool uartportParseFormat( const char * t_s, uartport_cfg_t * t_cfg ) {

  if ( !t_s || strlen( t_s ) != 3 || ( '7' != t_s[0] && '8' != t_s[0] ) || !strchr( "NEO", t_s[1] ) || !t_s[1] ||
       ( '1' != t_s[2] && '2' != t_s[2] ) ) {

    return false;
  }
  t_cfg->dataBits = (uint8_t)( t_s[0] - '0' );
  t_cfg->parity   = t_s[1];
  t_cfg->stopBits = (uint8_t)( t_s[2] - '0' );
  return true;
}

static bool cfgValid( const uartport_cfg_t * t_c ) {

  return t_c && t_c->baud >= kUartMinBaud && t_c->baud <= kUartMaxBaud && ( 7 == t_c->dataBits || 8 == t_c->dataBits ) &&
         ( 'N' == t_c->parity || 'E' == t_c->parity || 'O' == t_c->parity ) && ( 1 == t_c->stopBits || 2 == t_c->stopBits );
}

static bool sameCfg( const uartport_cfg_t * t_a, const uartport_cfg_t * t_b ) {

  return t_a->baud == t_b->baud && t_a->dataBits == t_b->dataBits && t_a->parity == t_b->parity &&
         t_a->stopBits == t_b->stopBits && t_a->rs485 == t_b->rs485;
}

err_t uartportOpen( const uartport_cfg_t * t_cfg ) {

  if ( !cfgValid( t_cfg ) ) {

    return ERR_BAD_ARGS;
  }
  halMutexLock( m_lock );
  err_t err = ERR_OK;
  if ( !m_open || !sameCfg( &m_cfg, t_cfg ) ) {

    hal_uart_cfg_t c = { .baud     = t_cfg->baud,
                         .dataBits = t_cfg->dataBits,
                         .parity   = t_cfg->parity,
                         .stopBits = t_cfg->stopBits,
                         .rs485    = t_cfg->rs485 };
    bool           was = m_open;
    err                = halUartOpen( &c );
    m_open             = ERR_OK == err;
    m_cfg              = *t_cfg;
    m_aheadN           = 0;  // the HAL dropped its received bytes too
    if ( m_open && !was ) {

      logWrite( HAL_LOG_INFO, "J40 UART open at %u baud: the debug console is off the J40 pads", (unsigned)t_cfg->baud );
    }
  }
  halMutexUnlock( m_lock );
  return err;
}

void uartportClose( void ) {

  halMutexLock( m_lock );
  if ( m_open ) {

    halUartClose();
    m_open   = false;
    m_aheadN = 0;
    logWrite( HAL_LOG_INFO, "J40 UART closed: the debug console is back on the J40 pads" );
  }
  halMutexUnlock( m_lock );
}

bool uartportIsOpen( void ) { return m_open; }

void uartportLock( void ) { halMutexLock( m_lock ); }

void uartportUnlock( void ) { halMutexUnlock( m_lock ); }

err_t uartportWrite( const uint8_t * t_buf, size_t t_n ) {

  halMutexLock( m_lock );
  size_t sent = m_open ? halUartWrite( t_buf, t_n ) : 0;
  halMutexUnlock( m_lock );
  return m_open && sent == t_n ? ERR_OK : ERR_BUS;
}

// One received byte, the look-ahead first. Called with m_lock held.
static bool takeByte( uint8_t * t_b ) {

  if ( m_aheadN ) {

    *t_b = m_ahead[0];
    memmove( m_ahead, m_ahead + 1, --m_aheadN );
    return true;
  }
  return 1 == halUartRead( t_b, 1 );
}

err_t uartportRead( uint8_t * t_buf, size_t t_n, int t_until, uint32_t t_timeoutUs, size_t * t_got ) {

  uint64_t start = halNowUs();
  *t_got         = 0;
  while ( m_open ) {

    // One byte at a time: what follows the end byte stays for the next read.
    bool ended = false;
    halMutexLock( m_lock );
    while ( !ended && *t_got < t_n && takeByte( t_buf + *t_got ) ) {

      ended = t_until >= 0 && t_buf[*t_got] == (uint8_t)t_until;
      ( *t_got )++;
    }
    halMutexUnlock( m_lock );
    if ( ended ) {

      return ERR_OK;
    }
    if ( *t_got >= t_n ) {

      return ERR_OK;
    }
    if ( halNowUs() - start >= t_timeoutUs ) {

      return ERR_TIMEOUT;
    }
    halDelayMs( 1 );
  }
  return ERR_BUS;
}

void uartportFlush( void ) {

  halMutexLock( m_lock );
  if ( m_open ) {

    halUartFlushRx();
  }
  m_aheadN = 0;
  halMutexUnlock( m_lock );
}

size_t uartportAvailable( void ) {

  halMutexLock( m_lock );
  while ( m_open && m_aheadN < kUartAheadMax && 1 == halUartRead( m_ahead + m_aheadN, 1 ) ) {

    m_aheadN++;
  }
  size_t n = m_open ? m_aheadN : 0;
  halMutexUnlock( m_lock );
  return n;
}

uint32_t uartportByteUs( const uartport_cfg_t * t_cfg ) {

  uint32_t bits = 1u + t_cfg->dataBits + ( 'N' != t_cfg->parity ) + t_cfg->stopBits;
  return t_cfg->baud ? ( bits * 1000000u + t_cfg->baud - 1 ) / t_cfg->baud : 0;
}
