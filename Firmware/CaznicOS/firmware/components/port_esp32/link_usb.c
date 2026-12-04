// link_usb.c – The USB link: USB-Serial-JTAG of the ESP32-S3 (no CDC stack, the ROM flasher uses the same port).
// A reader task blocks on the RX buffer and pushes every byte into the core; writes never wait.
#include "caznic/core.h"
#include "driver/usb_serial_jtag.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "port.h"

enum {
  kTxBuffer    = 8192,  // several protocol lines; a full buffer refuses the next line instead of blocking
  kRxBuffer    = 2048,  // one maximum-length line (kLineMax)
  kReaderStack = 3072,
  kReaderPrio  = 9,     // just above the link task (8), which consumes what this task pushes
  kReaderCore  = 0,     // with the link task (PLAN §3.4)
};

static bool m_started = false;

static void usbReader( void * t_arg ) {

  (void)t_arg;
  static uint8_t buf[256];
  for ( ;; ) {

    int n = usb_serial_jtag_read_bytes( buf, sizeof buf, portMAX_DELAY );
    if ( n > 0 ) {

      linkRxBytes( LINK_USB, buf, (size_t)n );
    }
  }
}

void portUsbStart( void ) {

  usb_serial_jtag_driver_config_t cfg = { .tx_buffer_size = kTxBuffer, .rx_buffer_size = kRxBuffer };
  if ( ESP_OK != usb_serial_jtag_driver_install( &cfg ) ) {

    return;
  }
  m_started = pdPASS == xTaskCreatePinnedToCore( usbReader, "usb_rx", kReaderStack, NULL, kReaderPrio, NULL, kReaderCore );
}

// The driver takes a whole chunk or nothing, so the result is either t_n or 0 (the core retries later).
size_t portUsbWrite( const uint8_t * t_buf, size_t t_n ) {

  if ( !m_started || !usb_serial_jtag_is_connected() ) {

    return 0;
  }
  int n = usb_serial_jtag_write_bytes( t_buf, t_n, 0 );
  return n > 0 ? (size_t)n : 0;
}

bool portUsbConnected( void ) { return m_started && usb_serial_jtag_is_connected(); }
