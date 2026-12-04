// USB-Serial-JTAG (native USB-C) as protocol link
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void usbLinkInit( void );
int  usbLinkRead( uint8_t * t_buf, size_t t_max );          // non-blocking
void usbLinkWrite( const uint8_t * t_data, size_t t_len );  // drops if host is not reading
bool usbLinkConnected( void );
