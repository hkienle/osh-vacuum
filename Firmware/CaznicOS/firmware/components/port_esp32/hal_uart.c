// hal_uart.c – UART on J40: UART1 on the TXD0 / RXD0 pads (IO43 / IO44), RS-485 direction on IO2.
// The pads normally carry the debug console (UART0). Opening routes them to UART1; closing routes them back. UART2
// stays with the motor on J61 (hal_motor.c), so a J40 module and a UART motor never collide (proposal §2.1).
#include "board.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "hal/hal.h"
#include "port.h"

#define J40_UART    UART_NUM_1
#define CONSOLE_UART UART_NUM_0

static const char * const kTag = "uart";

enum {
  kRxBuffer   = 1024,  // larger than the 128-byte FIFO: a whole NMEA burst fits
  kTxBuffer   = 0,     // writes go straight to the FIFO; halUartWrite waits until they are out
  kMaxBaud    = 1000000,
  kMinBaud    = 300,
};

static bool           m_open = false;
static hal_uart_cfg_t m_cfg;

static uart_parity_t parity( char t_p ) { return 'E' == t_p ? UART_PARITY_EVEN : 'O' == t_p ? UART_PARITY_ODD : UART_PARITY_DISABLE; }

static void consoleBack( void ) {

  // The pads' own function (IO_MUX) is UART0, so the console is whole again.
  uart_set_pin( CONSOLE_UART, PIN_J40_TXD, PIN_J40_RXD, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE );
}

static void io2Float( void ) {

  gpio_reset_pin( PIN_J40_IO2 );
  gpio_set_direction( PIN_J40_IO2, GPIO_MODE_INPUT );
  gpio_set_pull_mode( PIN_J40_IO2, GPIO_FLOATING );
}

// Deletes the driver and hands the pads back to the console.
static void release( void ) {

  uart_driver_delete( J40_UART );
  m_open = false;
  if ( m_cfg.rs485 ) {

    io2Float();
  }
  consoleBack();
}

bool portUartRs485( void ) { return m_open && m_cfg.rs485; }

err_t halUartOpen( const hal_uart_cfg_t * t_cfg ) {

  if ( !t_cfg || t_cfg->baud < kMinBaud || t_cfg->baud > kMaxBaud || ( 7 != t_cfg->dataBits && 8 != t_cfg->dataBits ) ||
       ( 1 != t_cfg->stopBits && 2 != t_cfg->stopBits ) ) {

    return ERR_BAD_ARGS;
  }
  uart_config_t uc = {
    .baud_rate  = (int)t_cfg->baud,
    .data_bits  = 7 == t_cfg->dataBits ? UART_DATA_7_BITS : UART_DATA_8_BITS,
    .parity     = parity( t_cfg->parity ),
    .stop_bits  = 2 == t_cfg->stopBits ? UART_STOP_BITS_2 : UART_STOP_BITS_1,
    .flow_ctrl  = UART_HW_FLOWCTRL_DISABLE,
    .source_clk = UART_SCLK_DEFAULT,
  };
  if ( t_cfg->rs485 ) {

    portSpiForgetIo2();  // IO2 becomes the RS-485 direction line
  }
  // An open port is reconfigured in place: the pads stay with UART1, so no console text reaches the module between
  // the old settings and the new ones.
  bool      was = m_open;
  esp_err_t err = ESP_OK;
  if ( was ) {

    uart_wait_tx_done( J40_UART, pdMS_TO_TICKS( 50 ) );
    if ( m_cfg.rs485 && !t_cfg->rs485 ) {

      io2Float();  // no longer the direction line
    }
  }
  else {

    err = uart_driver_install( J40_UART, kRxBuffer, kTxBuffer, 0, NULL, 0 );
  }
  if ( ESP_OK == err ) {

    err = uart_param_config( J40_UART, &uc );
  }
  if ( ESP_OK == err ) {

    err = uart_set_pin( J40_UART, PIN_J40_TXD, PIN_J40_RXD, t_cfg->rs485 ? PIN_J40_IO2 : UART_PIN_NO_CHANGE,
                        UART_PIN_NO_CHANGE );
  }
  if ( ESP_OK == err && !was ) {

    ESP_LOGI( kTag, "J40 UART in use: the console moves to the app's log" );  // the pads are UART1's: not on J40
  }
  if ( ESP_OK == err ) {

    err = uart_set_mode( J40_UART, t_cfg->rs485 ? UART_MODE_RS485_HALF_DUPLEX : UART_MODE_UART );
  }
  m_cfg  = *t_cfg;
  m_open = true;
  if ( ESP_OK != err ) {

    release();
    ESP_LOGE( kTag, "J40 UART did not start (%s)", esp_err_to_name( err ) );
    return ERR_BUS;
  }
  uart_flush_input( J40_UART );
  return ERR_OK;
}

void halUartClose( void ) {

  if ( !m_open ) {

    return;
  }
  uart_wait_tx_done( J40_UART, pdMS_TO_TICKS( 50 ) );
  release();
  ESP_LOGI( kTag, "J40 UART released: the console is back" );
}

size_t halUartWrite( const uint8_t * t_buf, size_t t_n ) {

  if ( !m_open || !t_buf || 0 == t_n ) {

    return 0;
  }
  int n = uart_write_bytes( J40_UART, t_buf, t_n );
  // bits per character with start, parity and stop bits; twice that plus 20 ms as the bound
  uint32_t bits = 1u + m_cfg.dataBits + ( 'N' != m_cfg.parity ) + m_cfg.stopBits;
  uint32_t ms   = (uint32_t)( ( (uint64_t)t_n * bits * 2000u ) / m_cfg.baud ) + 20u;
  uart_wait_tx_done( J40_UART, pdMS_TO_TICKS( ms ) );
  return n > 0 ? (size_t)n : 0;
}

size_t halUartRead( uint8_t * t_buf, size_t t_max ) {

  if ( !m_open || !t_buf || 0 == t_max ) {

    return 0;
  }
  int n = uart_read_bytes( J40_UART, t_buf, (uint32_t)t_max, 0 );
  return n > 0 ? (size_t)n : 0;
}

void halUartFlushRx( void ) {

  if ( m_open ) {

    uart_flush_input( J40_UART );
  }
}
