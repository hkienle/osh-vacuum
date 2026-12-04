// hexbytes.h – Hex byte strings ("66 66 93", "??" wildcards) and the tokenizer of driver byte templates.
// A byte template is hex bytes mixed with {expr} or {expr:u16be} insertions (PLAN §5.3.1), and {crc:modbus}, the
// CRC-16/MODBUS of the bytes before it (low byte first); expressions are compiled by the caller, this module only
// splits the text.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Value of a hex digit (0–9, a–f, A–F), -1 for any other character.
int hexDigit( char t_c );

// Parses space-separated (or unseparated) hex byte pairs. "??" is a wildcard: the byte is 0 and its t_mask entry 0
// (t_mask may be NULL when wildcards are not allowed). Returns false on syntax errors or more than t_max bytes.
bool hexParse( const char * t_s, uint8_t * t_out, uint8_t * t_mask, size_t t_max, size_t * t_n );

// Formats bytes as uppercase pairs separated by spaces ("66 66 93"). Returns the length written.
size_t hexFormat( const uint8_t * t_b, size_t t_n, char * t_out, size_t t_size );

typedef enum { HEX_ENC_U8 = 0, HEX_ENC_U16BE, HEX_ENC_U16LE, HEX_ENC_U32BE, HEX_ENC_U32LE } hex_enc_t;

typedef enum { HEX_SEG_BYTE = 0, HEX_SEG_EXPR, HEX_SEG_CRC_MODBUS } hex_seg_kind_t;

// One segment of a byte template: a literal byte, an expression with its encoding, or a CRC of the bytes before it
// (enc HEX_ENC_U16LE).
typedef struct {
  uint8_t      kind;     // hex_seg_kind_t
  uint8_t      byte;     // HEX_SEG_BYTE
  uint8_t      enc;      // HEX_SEG_EXPR: hex_enc_t
  const char * expr;     // HEX_SEG_EXPR: start of the expression text (not terminated)
  size_t       exprLen;
  uint16_t     col;      // 1-based column of the segment in the template
} hex_seg_t;

// Reads the next segment at *t_cursor (t_start = beginning of the template, for columns). Returns 1 with a segment,
// 0 at the end, -1 on a syntax error (t_err receives a short message, the column is in t_seg->col).
int hexTemplateNext( const char ** t_cursor, const char * t_start, hex_seg_t * t_seg, const char ** t_err );

// Bytes produced by an encoding (1, 2 or 4).
uint8_t hexEncWidth( hex_enc_t t_enc );

// Writes t_v (truncated to uint32) with the given encoding; returns the number of bytes written.
uint8_t hexEncode( hex_enc_t t_enc, uint32_t t_v, uint8_t * t_out );

// Bytes a template segment produces.
static inline uint8_t hexSegWidth( const hex_seg_t * t_seg ) { return HEX_SEG_BYTE == t_seg->kind ? 1 : hexEncWidth( (hex_enc_t)t_seg->enc ); }

// CRC-16/MODBUS (reflected polynomial 0xA001, initial value 0xFFFF) of t_n bytes.
uint16_t hexCrcModbus( const uint8_t * t_b, size_t t_n );
