// codec.h – CRC-32 (IEEE 802.3, as used by zlib and the app) and Base64 for chunked transfers (PLAN §6.3).
// Pure functions without allocation.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// CRC-32 of a buffer. To checksum in pieces, pass the previous result as t_crc (start with 0).
uint32_t codecCrc32( uint32_t t_crc, const void * t_data, size_t t_n );

// Writes the CRC as 8 lowercase hex digits plus terminator.
void codecCrc32Hex( uint32_t t_crc, char t_out[9] );

// Parses 1..8 hex digits (any case). False on syntax errors.
bool codecHexU32( const char * t_s, uint32_t * t_out );

// Encodes t_n bytes; t_out must hold codecBase64Len(t_n) + 1 bytes. Returns the encoded length.
size_t codecBase64Len( size_t t_n );
size_t codecBase64Encode( const uint8_t * t_in, size_t t_n, char * t_out );

// Decodes standard padded Base64 (groups of four, at most "==" at the end, no trailing garbage, unused bits zero).
// False on anything else or if more than t_max bytes would result.
bool codecBase64Decode( const char * t_in, size_t t_len, uint8_t * t_out, size_t t_max, size_t * t_n );
