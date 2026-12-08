// hal_host.c – Host implementation of hal.h on a virtual clock: board state the plant and tests can inspect and drive.
// Single-threaded: mutexes and critical sections are no-ops; halDelayMs advances the virtual clock.
#include "hal_host.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static host_board_t m_board;
static uint64_t     m_nowUs = 0;
static host_i2c_fn  m_i2c   = NULL;
static host_spi_fn  m_spi   = NULL;
static host_uart_fn m_uart  = NULL;
static uint8_t      m_j40Rx[1024];  // J40 UART RX buffer (ring)
static size_t       m_j40RxHead, m_j40RxCount;
static int32_t      m_allocsLeft = -1;  // halHostFailAllocAfter
static host_link_fn m_linkFn[LINK_COUNT];
static bool         m_linkUp[LINK_COUNT];
static hal_fault_fn m_faultHandler = NULL;
static bool         m_logEcho      = false;
static int          m_mutexDummy   = 0;

host_board_t * halHostBoard( void ) { return &m_board; }

void halHostReset( bool t_coldBoot ) {

  uint32_t     boot   = m_board.bootCounter;
  hal_wake_t   wake   = m_board.wake;
  hal_button_t btn    = m_board.wakeBtn;
  uint32_t     resets = m_board.resetRequests;
  hal_reset_t  last   = m_board.lastReset;
  bool         held[BTN_COUNT];
  memcpy( held, m_board.buttons, sizeof held );
  memset( &m_board, 0, sizeof m_board );
  m_allocsLeft     = -1;
  m_board.ntcAdcOk = true;
  m_board.ntcMv    = 3250;  // open input: pulled up to 3V3_EXT
  m_board.chipC    = 35.0f;
  if ( !t_coldBoot ) {

    m_board.bootCounter   = boot;
    m_board.wake          = wake;
    m_board.wakeBtn       = btn;
    m_board.resetRequests = resets;  // observations for tests, not hardware state
    m_board.lastReset     = last;
    memcpy( m_board.buttons, held, sizeof held );  // a button held through the reset stays held
  }
  m_nowUs        = 0;
  m_faultHandler = NULL;
  m_j40RxHead = m_j40RxCount = 0;
}

void halHostAdvanceUs( uint64_t t_us ) { m_nowUs += t_us; }

void halHostSetI2c( host_i2c_fn t_fn ) { m_i2c = t_fn; }

void halHostSetSpi( host_spi_fn t_fn ) { m_spi = t_fn; }

void halHostSetUart( host_uart_fn t_fn ) { m_uart = t_fn; }

void halHostUartFeed( const uint8_t * t_buf, size_t t_n ) {

  for ( size_t k = 0; m_board.j40UartOpen && k < t_n && m_j40RxCount < sizeof m_j40Rx; ++k ) {

    m_j40Rx[( m_j40RxHead + m_j40RxCount++ ) % sizeof m_j40Rx] = t_buf[k];
  }
}

void halHostSetLink( hal_link_t t_link, host_link_fn t_fn, bool t_connected ) {

  m_linkFn[t_link] = t_fn;
  m_linkUp[t_link] = t_connected;
}

void halHostSetFaultLine( bool t_asserted ) {

  bool falling      = t_asserted && !m_board.faultLow;
  m_board.faultLow  = t_asserted;
  if ( falling ) {

    halOutputsKill();
    if ( m_faultHandler ) {

      m_faultHandler( true );
    }
  }
}

void halHostFaultGlitch( void ) {

  if ( !m_board.faultLow ) {

    halOutputsKill();
    if ( m_faultHandler ) {

      m_faultHandler( false );
    }
  }
}

host_i2c_fn halHostI2c( void ) { return m_i2c; }

void halHostSetLogEcho( bool t_on ) { m_logEcho = t_on; }

// ---------------------------------------------------------------- time and synchronisation

uint32_t halNowMs( void ) { return (uint32_t)( m_nowUs / 1000u ); }

uint64_t halNowUs( void ) { return m_nowUs; }

void halDelayMs( uint32_t t_ms ) { m_nowUs += (uint64_t)t_ms * 1000u; }

void halDelayUs( uint32_t t_us ) { m_nowUs += t_us; }

hal_mutex_t halMutexCreate( void ) { return &m_mutexDummy; }

void halMutexLock( hal_mutex_t t_m ) { (void)t_m; }

void halMutexUnlock( hal_mutex_t t_m ) { (void)t_m; }

void halCriticalEnter( void ) {}

void halCriticalExit( void ) {}

// ---------------------------------------------------------------- memory

void halHostFailAllocAfter( int32_t t_n ) { m_allocsLeft = t_n; }

void * halMemAlloc( size_t t_size, uint32_t t_caps ) {

  (void)t_caps;
  if ( 0 == m_allocsLeft ) {

    return NULL;
  }
  m_allocsLeft -= m_allocsLeft > 0;
  return malloc( t_size );
}

void halMemFree( void * t_ptr ) { free( t_ptr ); }

// ---------------------------------------------------------------- outputs

void halRailSet( hal_rail_t t_rail, bool t_on ) { m_board.rails[t_rail] = t_on; }

bool halRailGet( hal_rail_t t_rail ) { return m_board.rails[t_rail]; }

void halMotorEnable( bool t_on ) { m_board.motorEn = t_on; }

void halBrushEnable( bool t_on ) { m_board.brushEn = t_on; }

void halOutputsKill( void ) {

  m_board.motorEn = false;
  m_board.brushEn = false;
  m_board.kills++;
}

bool halFaultLineLow( void ) { return m_board.faultLow; }

void halFaultSetHandler( hal_fault_fn t_handler ) { m_faultHandler = t_handler; }

void halMotorSigMode( hal_motsig_t t_mode ) {

  m_board.sigMode = t_mode;
  if ( MOTSIG_PWM != t_mode ) {

    m_board.pwmDuty = 0;
  }
}

void halMotorPwm( float t_freqHz, float t_duty01 ) {

  m_board.pwmFreqHz = t_freqHz;
  m_board.pwmDuty   = t_duty01 < 0 ? 0 : t_duty01 > 1 ? 1 : t_duty01;
}

void halMotorUartConfig( uint32_t t_baud, char t_parity ) {

  m_board.uartBaud   = t_baud;
  m_board.uartParity = t_parity;
}

size_t halMotorUartWrite( const uint8_t * t_buf, size_t t_n ) {

  size_t room = sizeof m_board.uartTx - m_board.uartTxN;
  memcpy( m_board.uartTx + m_board.uartTxN, t_buf, t_n < room ? t_n : room );
  m_board.uartTxN += t_n < room ? t_n : room;
  if ( m_board.uartWrites < sizeof m_board.uartTxMs / sizeof m_board.uartTxMs[0] ) {

    m_board.uartTxMs[m_board.uartWrites] = halNowMs();
  }
  m_board.uartWrites++;
  return t_n;
}

size_t halMotorUartRead( uint8_t * t_buf, size_t t_max ) {

  size_t n = m_board.uartRxN - m_board.uartRxAt;
  n        = n < t_max ? n : t_max;
  memcpy( t_buf, m_board.uartRx + m_board.uartRxAt, n );
  m_board.uartRxAt += n;
  return n;
}

uint32_t halTachoCount( void ) { return m_board.tacho; }

bool halButtonRaw( hal_button_t t_btn ) { return t_btn < BTN_COUNT && m_board.buttons[t_btn]; }

void halStatLed( bool t_on ) { m_board.statLed = t_on; }

void halLedsWrite( const uint8_t * t_grb, size_t t_count ) {

  if ( t_count > kMaxLedPixels ) {

    t_count = kMaxLedPixels;
  }
  memcpy( m_board.leds, t_grb, t_count * 3 );
  m_board.ledCount = t_count;
  m_board.ledWrites++;
}

bool halNtcMillivolts( uint32_t * t_mv ) {

  *t_mv = m_board.ntcMv;
  return m_board.ntcAdcOk;
}

bool halChipTempC( float * t_c ) {

  *t_c = m_board.chipC;
  return true;
}

// ---------------------------------------------------------------- I2C

err_t halI2cXfer( uint8_t t_addr, const uint8_t * t_w, size_t t_wn, uint8_t * t_r, size_t t_rn ) {

  if ( !m_board.rails[RAIL_3V3_EXT] ) {

    return ERR_BUS;  // pull-ups unpowered: SDA/SCL stuck low
  }
  if ( m_board.i2cSdaStuck ) {

    m_nowUs += 1000;
    return ERR_BUS;  // the controller cannot generate a START
  }
  m_nowUs += 100 + ( t_wn + t_rn ) * 25;  // ~400 kHz transfer time
  return m_i2c ? m_i2c( t_addr, t_w, t_wn, t_r, t_rn ) : ERR_NACK;
}

void halI2cSetSpeed( uint32_t t_hz ) { m_board.i2cSpeed = t_hz; }

err_t halI2cRecover( void ) {

  m_board.i2cRecovers++;
  if ( !m_board.rails[RAIL_3V3_EXT] ) {

    return ERR_BUS;
  }
  m_board.i2cSdaStuck = false;  // nine clocks let the device finish its byte
  return ERR_OK;
}

void halI2cLineLevels( bool * t_sda, bool * t_scl ) {

  *t_sda = m_board.rails[RAIL_3V3_EXT] && !m_board.i2cSdaStuck;
  *t_scl = m_board.rails[RAIL_3V3_EXT];
}

// ---------------------------------------------------------------- J40: SPI and UART

err_t halSpiXferEx( const hal_spi_dev_t * t_dev, const uint8_t * t_tx, uint8_t * t_rx, size_t t_n, bool t_keepCs ) {

  if ( !t_dev || t_dev->cs >= HAL_SPI_CS_COUNT || t_dev->mode > 3 || 0 == t_dev->hz ||
       ( t_dev->dc >= 0 && HAL_SPI_CS_IO2 == t_dev->cs ) ) {

    return ERR_BAD_ARGS;
  }
  if ( 0 == t_n ) {

    m_board.spiCsKept = m_board.spiCsKept && t_keepCs;  // an empty transfer only ends a kept chip select
    return ERR_OK;
  }
  m_board.spiXfers++;
  m_board.spiCsKept = t_keepCs;
  if ( t_dev->dc >= 0 || HAL_SPI_CS_IO2 == t_dev->cs ) {

    m_board.j40Io2 = t_dev->dc >= 0 ? HOST_IO2_DC : HOST_IO2_CS;  // as hal_spi.c routes it
  }
  m_nowUs += 20 + ( (uint64_t)t_n * 8u * 1000000u + t_dev->hz - 1 ) / t_dev->hz;
  if ( t_rx ) {

    memset( t_rx, 0xFF, t_n );
  }
  return m_spi ? m_spi( t_dev, t_tx, t_rx, t_n ) : ERR_OK;
}

err_t halSpiXfer( const hal_spi_dev_t * t_dev, const uint8_t * t_tx, uint8_t * t_rx, size_t t_n ) {

  return halSpiXferEx( t_dev, t_tx, t_rx, t_n, false );
}

void halSpiRelease( void ) {

  m_board.spiReleases++;
  m_board.spiCsKept = false;
  if ( HOST_IO2_CS == m_board.j40Io2 || HOST_IO2_DC == m_board.j40Io2 ) {

    m_board.j40Io2 = HOST_IO2_FLOAT;  // only what SPI drove: an RS-485 direction line stays with the UART
  }
}

static unsigned uartBits( const hal_uart_cfg_t * t_c ) { return 1u + t_c->dataBits + ( 'N' != t_c->parity ) + t_c->stopBits; }

err_t halUartOpen( const hal_uart_cfg_t * t_cfg ) {

  if ( !t_cfg || t_cfg->baud < 300 || t_cfg->baud > 1000000 || t_cfg->dataBits < 7 || t_cfg->dataBits > 8 ||
       !strchr( "NEO", t_cfg->parity ) || !t_cfg->parity || t_cfg->stopBits < 1 || t_cfg->stopBits > 2 ) {

    return ERR_BAD_ARGS;
  }
  if ( t_cfg->rs485 || HOST_IO2_DE == m_board.j40Io2 ) {

    m_board.j40Io2 = t_cfg->rs485 ? HOST_IO2_DE : HOST_IO2_FLOAT;
  }
  m_board.j40Uart     = *t_cfg;
  m_board.j40UartOpen = true;
  m_board.j40UartOpens++;
  m_j40RxHead = m_j40RxCount = 0;
  return ERR_OK;
}

void halUartClose( void ) {

  m_board.j40UartOpen = false;
  m_j40RxHead = m_j40RxCount = 0;
  if ( HOST_IO2_DE == m_board.j40Io2 ) {

    m_board.j40Io2 = HOST_IO2_FLOAT;
  }
}

size_t halUartWrite( const uint8_t * t_buf, size_t t_n ) {

  if ( !m_board.j40UartOpen ) {

    return 0;
  }
  m_nowUs += ( (uint64_t)t_n * uartBits( &m_board.j40Uart ) * 1000000u + m_board.j40Uart.baud - 1 ) / m_board.j40Uart.baud;
  if ( m_uart ) {

    m_uart( t_buf, t_n );
  }
  return t_n;
}

size_t halUartRead( uint8_t * t_buf, size_t t_max ) {

  size_t n = 0;
  while ( n < t_max && m_j40RxCount ) {

    t_buf[n++]  = m_j40Rx[m_j40RxHead];
    m_j40RxHead = ( m_j40RxHead + 1 ) % sizeof m_j40Rx;
    m_j40RxCount--;
  }
  return n;
}

void halUartFlushRx( void ) { m_j40RxHead = m_j40RxCount = 0; }

// ---------------------------------------------------------------- link

size_t halLinkWrite( hal_link_t t_link, const uint8_t * t_buf, size_t t_n ) {

  if ( m_linkFn[t_link] ) {

    m_linkFn[t_link]( t_link, t_buf, t_n );
  }
  return t_n;
}

bool halLinkConnected( hal_link_t t_link ) { return m_linkUp[t_link]; }

void halBleSet( const char * t_name, hal_ble_t t_state ) {

  m_board.ble = t_state;
  snprintf( m_board.bleName, sizeof m_board.bleName, "%s", t_name );
  if ( HAL_BLE_OFF == t_state && m_linkUp[LINK_BLE] ) {

    m_linkUp[LINK_BLE] = false;  // the device ends the Bluetooth connection
  }
}

// ---------------------------------------------------------------- system

void halReset( hal_reset_t t_mode ) {

  m_board.resetRequests++;
  m_board.lastReset = t_mode;
}

void halSleep( void ) { m_board.sleepRequested = true; }

hal_wake_t halWakeCause( hal_button_t * t_btn ) {

  if ( t_btn ) {

    *t_btn = m_board.wakeBtn;
  }
  return m_board.wake;
}

void halChipInfo( hal_chip_info_t * t_info ) {

  memset( t_info, 0, sizeof *t_info );
  strcpy( t_info->model, "host" );
  strcpy( t_info->mac, "02:00:00:00:CA:21" );
  strcpy( t_info->resetReason, "power_on" );
  t_info->flashBytes = 16u * 1024u * 1024u;
  t_info->psramBytes = 8u * 1024u * 1024u;
  t_info->cpuMhz     = 240;
}

uint32_t halBootCounterGet( void ) { return m_board.bootCounter; }

void halBootCounterSet( uint32_t t_value ) { m_board.bootCounter = t_value; }

void halLog( hal_log_level_t t_level, const char * t_text ) {

  static const char * const kTags[] = { "E", "W", "I", "D" };
  if ( m_logEcho ) {

    fprintf( stderr, "[%8.3f] %s %s\n", (double)m_nowUs / 1e6, kTags[t_level & 3], t_text );
  }
}
