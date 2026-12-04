// Shared types, JSON helpers and the measurement state
#pragma once
#include <math.h>
#include <stdbool.h>
#include <stdint.h>

#include "cJSON.h"

typedef enum { LINK_NONE = 0, LINK_USB = 1, LINK_BLE = 2, LINK_LOCAL = 3 } link_t;

typedef struct {
  link_t link;
  cJSON * data;     // response "data" object
  cJSON * resp;     // whole response
  char    err[160];
} ctx_t;

uint32_t nowMs( void );
void     delayMs( uint32_t t_ms );

void        ctxWarn( ctx_t * t_ctx, const char * t_fmt, ... );
bool        ctxFail( ctx_t * t_ctx, const char * t_fmt, ... );
double      jNum( const cJSON * t_o, const char * t_key, double t_def );
const char* jStr( const cJSON * t_o, const char * t_key, const char * t_def );
bool        jBool( const cJSON * t_o, const char * t_key, bool t_def );
bool        jIsNum( const cJSON * t_o, const char * t_key );
bool        jIsBool( const cJSON * t_o, const char * t_key );
bool        jIsStr( const cJSON * t_o, const char * t_key );
void        jAddNum( cJSON * t_o, const char * t_key, double t_v, int t_dec );  // NAN -> null

typedef struct {
  bool  valid;
  float v, i, p, dieT;
  uint16_t diag;
} ina_reading_t;

typedef struct {
  ina_reading_t ina;
  bool          usbOnly;
  float         ah, wh, vmin, vmax, imax;
  float         ntcC, ntcR;
  const char *  ntcSt;
  float         chipC;
  float         rpm, tachoHz;
} state_t;

extern state_t g;
