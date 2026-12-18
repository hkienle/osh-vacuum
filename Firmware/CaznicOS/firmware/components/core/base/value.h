// value.h – Port value type (num, bool, color, text) with a valid flag, and the implicit link conversions.
// Conversion rules are those of PLAN §4.1; text values are UTF-8 up to U+017F, with the degree sign as one byte.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "caznic/limits.h"

typedef enum { VAL_NUM = 0, VAL_BOOL, VAL_COLOR, VAL_TEXT, VAL_TYPE_COUNT } val_type_t;

// Internal text is UTF-8 limited to what the display fonts draw: printable ASCII, Latin-1 (U+00A0–U+00FF) and Latin
// Extended-A (U+0100–U+017F), so "János", "Łódź" or "Dvořák" keep their letters. The degree sign is the one byte
// 0x7F (kTextDegree), which saves a byte in units; "°" as UTF-8 draws too. Text crossing the protocol is plain UTF-8;
// valueTextFromUtf8 / valueTextToUtf8 translate at the boundary. kTextMax counts bytes: an accented letter takes two.
enum { kTextDegree = 0x7F };

typedef struct {
  uint8_t type;   // val_type_t
  bool    valid;  // false = no trustworthy value right now
  union {
    float        num;
    bool         b;
    uint32_t     color;  // 0xRRGGBB
    const char * text;   // NUL-terminated, at most kTextMax characters, owned by a node or binding
  };
} value_t;

// Formatting hints of a num port, used when a num feeds a text input.
typedef struct {
  uint8_t      decimals;
  const char * unit;  // NULL or "" for none
} value_fmt_t;

value_t valueNum( float t_v );
value_t valueBool( bool t_v );
value_t valueColor( uint32_t t_rgb );
value_t valueText( const char * t_s );
value_t valueInvalid( val_type_t t_type );

// "num" | "bool" | "color" | "text" ↔ val_type_t. Parse returns false for unknown names.
const char * valueTypeName( val_type_t t_type );
bool         valueTypeParse( const char * t_name, val_type_t * t_out );

// True if a link from t_from to t_to is allowed (equal types or an implicit conversion).
bool valueConvertible( val_type_t t_from, val_type_t t_to );

// Converts t_src to t_to. Text results are written to t_buf (kTextMax + 1 bytes). Invalid stays invalid; an invalid
// value converted to text becomes the valid text "--" so displays show a placeholder (PLAN §4.1).
value_t valueConvert( const value_t * t_src, val_type_t t_to, const value_fmt_t * t_fmt, char * t_buf );

// Formats a number with fixed decimals (0..6) and an optional unit ("23.5 °C"), as internal text.
void valueFormatNum( float t_v, uint8_t t_decimals, const char * t_unit, char * t_buf, size_t t_size );

// "#RRGGBB" (case-insensitive) ↔ 0xRRGGBB. Format writes 8 bytes including the terminator.
bool valueColorParse( const char * t_s, uint32_t * t_out );
void valueColorFormat( uint32_t t_rgb, char t_buf[8] );

// Exact equality including the valid flag (text compares contents).
bool valueEqual( const value_t * t_a, const value_t * t_b );

// UTF-8 → internal text: "°" → kTextDegree, greek mu → "µ", characters above U+017F, control characters and
// broken sequences → '?'. Truncates to t_size - 1 bytes, never inside a character. Returns the bytes written.
size_t valueTextFromUtf8( const char * t_in, char * t_out, size_t t_size );

// Internal text → UTF-8 (kTextDegree → "°", a cut sequence → '?'). Returns the number of bytes written.
size_t valueTextToUtf8( const char * t_in, char * t_out, size_t t_size );

// Entry t_k (from 0) of a comma-separated list such as "Eco, Normal, Turbo", trimmed, into t_out ("" when there is
// none; t_k < 0 copies nothing). Returns the number of entries, at most t_max.
int valueListItem( const char * t_list, int t_k, int t_max, char * t_out, size_t t_size );
