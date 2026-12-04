// BLE peripheral, Nordic UART Service (same UUIDs as the AAT testbench bridge)
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void bleLinkInit( const char * t_name );
void bleLinkSend( const uint8_t * t_data, size_t t_len );  // splits into MTU-sized notifications
bool bleLinkConnected( void );
