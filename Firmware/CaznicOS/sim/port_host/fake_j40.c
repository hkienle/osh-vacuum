// fake_j40.c – J40 devices for the simulator. A UART device answers each write with the read lines that follow the
// matching "tx" line of its vector, delivered at once to the host UART's receive buffer.
#include "fake_j40.h"

#include <string.h>

#include "hal_host.h"

static fake_replay_t *  m_spi[2];
static fake_replay_t *  m_uart;
static fake_j40_xfer_t  m_log[kFakeJ40Log];
static uint32_t         m_count;

static void logXfer( bool t_uart, uint8_t t_cs, int8_t t_dc, const uint8_t * t_b, size_t t_n ) {

  fake_j40_xfer_t * e = &m_log[m_count++ % kFakeJ40Log];
  *e                  = ( fake_j40_xfer_t ){ .uart = t_uart, .cs = t_cs, .dc = t_dc, .n = t_n };
  if ( t_b ) {

    memcpy( e->b, t_b, t_n < sizeof e->b ? t_n : sizeof e->b );
  }
}

static err_t spiXfer( const hal_spi_dev_t * t_dev, const uint8_t * t_tx, uint8_t * t_rx, size_t t_n ) {

  uint8_t cs = HAL_SPI_CS_IO2 == t_dev->cs;
  logXfer( false, cs, t_dev->dc, t_tx, t_n );
  return m_spi[cs] ? fakeReplaySpi( m_spi[cs], t_tx, t_rx, t_n ) : ERR_OK;
}

static void uartWrite( const uint8_t * t_buf, size_t t_n ) {

  uint8_t answer[128];
  size_t  n;
  logXfer( true, 0, -1, t_buf, t_n );
  if ( !m_uart ) {

    return;
  }
  fakeReplayXfer( m_uart, t_buf, t_n, NULL, 0 );
  while ( ( n = fakeReplayRead( m_uart, answer, sizeof answer ) ) > 0 ) {

    halHostUartFeed( answer, n );
  }
}

void fakeJ40Reset( void ) {

  m_spi[0] = m_spi[1] = NULL;
  m_uart              = NULL;
  memset( m_log, 0, sizeof m_log );
  m_count = 0;
  halHostSetSpi( spiXfer );
  halHostSetUart( uartWrite );
}

void fakeJ40SetSpi( uint8_t t_cs, fake_replay_t * t_replay ) { m_spi[t_cs ? 1 : 0] = t_replay; }

void fakeJ40SetUart( fake_replay_t * t_replay ) { m_uart = t_replay; }

size_t fakeJ40LogCount( void ) { return m_count < kFakeJ40Log ? m_count : kFakeJ40Log; }

const fake_j40_xfer_t * fakeJ40LogAt( size_t t_index ) {

  size_t first = m_count < kFakeJ40Log ? 0 : m_count - kFakeJ40Log;
  return t_index < fakeJ40LogCount() ? &m_log[( first + t_index ) % kFakeJ40Log] : NULL;
}

uint32_t fakeJ40Xfers( void ) { return m_count; }
