#include "link_usb.h"

#include "driver/usb_serial_jtag.h"
#include "freertos/FreeRTOS.h"

void usbLinkInit( void ) {

  usb_serial_jtag_driver_config_t cfg = {
    .tx_buffer_size = 8192,
    .rx_buffer_size = 2048,
  };
  ESP_ERROR_CHECK( usb_serial_jtag_driver_install( &cfg ) );
}

int usbLinkRead( uint8_t * t_buf, size_t t_max ) {

  return usb_serial_jtag_read_bytes( t_buf, t_max, 0 );
}

void usbLinkWrite( const uint8_t * t_data, size_t t_len ) {

  if ( !usb_serial_jtag_is_connected() ) {

    return;
  }
  // short timeout: never stall the loop when the host stops reading
  usb_serial_jtag_write_bytes( t_data, t_len, pdMS_TO_TICKS( 5 ) );
}

bool usbLinkConnected( void ) {

  return usb_serial_jtag_is_connected();
}
