// codec.h – CRC-32 (IEEE 802.3, as used by zlib and the app) and Base64 for chunked transfers (PLAN §6.3), SHA-256
// (FIPS 180-2) and lower-case hex for the content hashes of code packages (M23). Pure functions without allocation.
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

// ---------------------------------------------------------------- SHA-256

enum { kSha256Bytes = 32, kSha256Hex = 64 };

typedef struct {
  uint32_t h[8];
  uint64_t bytes;    // message length so far
  uint8_t  buf[64];  // the unfinished block
  size_t   n;
} codec_sha256_t;

// In pieces: Init, Update any number of times, Final (the context is spent afterwards).
void codecSha256Init( codec_sha256_t * t_s );
void codecSha256Update( codec_sha256_t * t_s, const void * t_data, size_t t_n );
void codecSha256Final( codec_sha256_t * t_s, uint8_t t_out[kSha256Bytes] );

// The hash of one buffer.
void codecSha256( const void * t_data, size_t t_n, uint8_t t_out[kSha256Bytes] );

// The hash of one buffer as 64 lower-case hex digits plus terminator.
void codecSha256Hex( const void * t_data, size_t t_n, char t_out[kSha256Hex + 1] );

// Lower-case hex of t_n bytes; t_out holds 2 * t_n + 1 bytes.
void codecHex( const uint8_t * t_in, size_t t_n, char * t_out );

// True if t_s is exactly 64 lower-case hex digits (a SHA-256 as manifests and the protocol write it).
bool codecSha256HexValid( const char * t_s );
