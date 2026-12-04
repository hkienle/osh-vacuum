#include "expport.h"

#include <string.h>

#include "board.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_rom_sys.h"

#define EXP_UART UART_NUM_1

static bool pairTest( int t_out, int t_in ) {

  gpio_reset_pin( t_out );
  gpio_reset_pin( t_in );
  gpio_set_direction( t_out, GPIO_MODE_OUTPUT );
  gpio_set_direction( t_in, GPIO_MODE_INPUT );
  gpio_set_pull_mode( t_in, GPIO_PULLDOWN_ONLY );
  bool ok = true;
  for ( int k = 0; k < 4 && ok; ++k ) {

    int lvl = k & 1;
    gpio_set_level( t_out, lvl );
    esp_rom_delay_us( 50 );
    ok = gpio_get_level( t_in ) == lvl;
  }
  gpio_reset_pin( t_out );
  gpio_reset_pin( t_in );
  return ok;
}

static bool uartTest( void ) {

  uart_config_t uc = { .baud_rate = 115200, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
                       .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT };
  if ( ESP_OK != uart_driver_install( EXP_UART, 256, 0, 0, NULL, 0 ) ) {

    return false;
  }
  uart_param_config( EXP_UART, &uc );
  uart_set_pin( EXP_UART, PIN_TXD0, PIN_RXD0, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE );
  uart_flush_input( EXP_UART );
  const char * msg = "J40-LOOP";
  uart_write_bytes( EXP_UART, msg, strlen( msg ) );
  char got[16] = { 0 };
  int  n       = uart_read_bytes( EXP_UART, (uint8_t*)got, strlen( msg ), pdMS_TO_TICKS( 50 ) );
  uart_driver_delete( EXP_UART );
  // give the pins back to the console UART0
  uart_set_pin( UART_NUM_0, PIN_TXD0, PIN_RXD0, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE );
  return n == (int)strlen( msg ) && 0 == memcmp( got, msg, n );
}

bool expLoopTest( ctx_t * t_ctx ) {

  bool spi  = pairTest( PIN_EXP_MOSI, PIN_EXP_MISO );
  bool gp   = pairTest( PIN_EXP_CS, PIN_EXP_IO2 );
  bool uart = uartTest();
  cJSON_AddBoolToObject( t_ctx->data, "spi", spi );
  cJSON_AddBoolToObject( t_ctx->data, "uart0", uart );
  cJSON_AddBoolToObject( t_ctx->data, "gpio", gp );
  cJSON_AddBoolToObject( t_ctx->data, "pass", spi && uart && gp );
  return true;
}
