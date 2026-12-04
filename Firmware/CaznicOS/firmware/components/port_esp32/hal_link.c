// hal_link.c – halLinkWrite / halLinkConnected: hands each call to the transport it names (link_usb.c, link_ble.c).
#include "hal/hal.h"
#include "port.h"

size_t halLinkWrite( hal_link_t t_link, const uint8_t * t_buf, size_t t_n ) {

  switch ( t_link ) {

  case LINK_USB: return portUsbWrite( t_buf, t_n );
  case LINK_BLE: return portBleWrite( t_buf, t_n );
  default:       return 0;
  }
}

void halBleSet( const char * t_name, hal_ble_t t_state ) { portBleSet( t_name, t_state ); }

bool halLinkConnected( hal_link_t t_link ) {

  switch ( t_link ) {

  case LINK_USB: return portUsbConnected();
  case LINK_BLE: return portBleConnected();
  default:       return false;
  }
}
