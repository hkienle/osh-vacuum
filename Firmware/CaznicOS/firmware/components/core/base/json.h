// json.h – Thin cJSON helpers (typed getters, value conversion) and a bounded string builder for hot paths.
// cJSON allocates through memAlloc(MEM_BIG) once jsonInit() ran, so all JSON trees live in PSRAM on the device.
#pragma once

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>

#include "base/err.h"
#include "base/value.h"
#include "cJSON.h"

// Installs the memory hooks. Call once before any other cJSON use.
void jsonInit( void );

// Parses t_len bytes (no terminator needed). NULL on syntax error and on numbers out of double range (1e999).
cJSON * jsonParse( const char * t_text, size_t t_len );

// Prints unformatted into a new memAlloc block (free with memFree). NULL on failure.
char * jsonPrint( const cJSON * t_item );

// Lenient getters: return t_def when the key is missing or has the wrong type.
double       jsonNum( const cJSON * t_obj, const char * t_key, double t_def );
const char * jsonStr( const cJSON * t_obj, const char * t_key, const char * t_def );
bool         jsonBool( const cJSON * t_obj, const char * t_key, bool t_def );

// Strict getters: false when the key is missing or has the wrong type.
bool jsonGetNum( const cJSON * t_obj, const char * t_key, double * t_out );
bool jsonGetStr( const cJSON * t_obj, const char * t_key, const char ** t_out );
bool jsonGetBool( const cJSON * t_obj, const char * t_key, bool * t_out );

// Member t_key of t_obj (case-sensitive), NULL if t_obj is not an object or has no such member.
const cJSON * jsonGet( const cJSON * t_obj, const char * t_key );

// True if t_item is a number without fractional part.
bool jsonIsInt( const cJSON * t_item );

// A float as a JSON number with its shortest round-trip decimal form (0.1f prints as 0.1, not 0.100000001).
cJSON * jsonFloat( float t_v );

// Adds a float to an object (see jsonFloat). Returns the new item, NULL if it could not be added.
cJSON * jsonAddFloat( cJSON * t_obj, const char * t_key, float t_v );

// cJSON_AddItemToObject that deletes t_item when it cannot be added (the key copy failed or t_obj is NULL), so a
// failed allocation does not leak the item. Returns false then; t_item must not be used afterwards.
bool jsonAdd( cJSON * t_obj, const char * t_key, cJSON * t_item );

// The same for arrays: appends t_item or deletes it when t_arr is NULL.
bool jsonPush( cJSON * t_arr, cJSON * t_item );

// Port value → JSON: num → number, bool → true/false, color → "#RRGGBB", text → UTF-8 string, invalid → null.
cJSON * jsonFromValue( const value_t * t_v );

// JSON → port value of the given type. Text is converted to internal form into t_textBuf (kTextMax + 1 bytes).
// JSON null gives an invalid value. Returns false if the JSON type does not fit.
bool jsonToValue( const cJSON * t_item, val_type_t t_type, value_t * t_out, char * t_textBuf );

// Problem list → JSON array of {rule, severity, node?, port?, param?, path?, col?, msg} (PLAN §4.6, §6.4); empty
// fields are left out.
cJSON * jsonFromProblems( const problems_t * t_list );

// ---------------------------------------------------------------- bounded builder for telemetry frames
typedef struct {
  char * buf;
  size_t cap;
  size_t len;
  bool   overflow;  // set when a write did not fit; the content is then truncated
} jbuf_t;

void jbufInit( jbuf_t * t_b, char * t_buf, size_t t_cap );
void jbufRaw( jbuf_t * t_b, const char * t_s );                  // appends as is
void jbufPrintf( jbuf_t * t_b, const char * t_fmt, ... ) __attribute__( ( format( printf, 2, 3 ) ) );
void jbufString( jbuf_t * t_b, const char * t_s );               // appends a quoted, escaped JSON string
void jbufFloat( jbuf_t * t_b, float t_v );                       // shortest form; NaN / inf as null
void jbufValue( jbuf_t * t_b, const value_t * t_v );             // same mapping as jsonFromValue
