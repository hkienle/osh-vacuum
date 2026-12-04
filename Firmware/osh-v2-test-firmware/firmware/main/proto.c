#include "proto.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "link_ble.h"
#include "link_usb.h"

#define MAX_LINE      4096
#define MAX_HANDLERS  96

typedef struct {
  const char * cmd;
  handler_t    h;
} entry_t;

static entry_t              m_handlers[MAX_HANDLERS];
static int                  m_handlerCount = 0;
static StreamBufferHandle_t m_bleRx;
static char                 m_usbLine[MAX_LINE + 1];
static size_t               m_usbLen = 0;
static char                 m_bleLine[MAX_LINE + 1];
static size_t               m_bleLen = 0;
static uint32_t             m_lastRx[4];

state_t g = { .ntcC = NAN, .ntcR = NAN, .ntcSt = "off", .chipC = NAN };

//_____________________________________________________________________________ helpers
uint32_t nowMs( void ) { return (uint32_t)( esp_timer_get_time() / 1000 ); }
void     delayMs( uint32_t t_ms ) { vTaskDelay( pdMS_TO_TICKS( t_ms ? t_ms : 1 ) ); }

void ctxWarn( ctx_t * t_ctx, const char * t_fmt, ... ) {

  char    buf[160];
  va_list ap;
  va_start( ap, t_fmt );
  vsnprintf( buf, sizeof buf, t_fmt, ap );
  va_end( ap );
  if ( !t_ctx || !t_ctx->resp ) {

    return;
  }
  cJSON * w = cJSON_GetObjectItem( t_ctx->resp, "warn" );
  if ( !w ) {

    w = cJSON_AddArrayToObject( t_ctx->resp, "warn" );
  }
  cJSON_AddItemToArray( w, cJSON_CreateString( buf ) );
}

bool ctxFail( ctx_t * t_ctx, const char * t_fmt, ... ) {

  if ( !t_ctx ) {

    return false;
  }
  va_list ap;
  va_start( ap, t_fmt );
  vsnprintf( t_ctx->err, sizeof t_ctx->err, t_fmt, ap );
  va_end( ap );
  return false;
}

double jNum( const cJSON * t_o, const char * t_key, double t_def ) {

  const cJSON * v = cJSON_GetObjectItemCaseSensitive( t_o, t_key );
  return cJSON_IsNumber( v ) ? v->valuedouble : t_def;
}

const char * jStr( const cJSON * t_o, const char * t_key, const char * t_def ) {

  const cJSON * v = cJSON_GetObjectItemCaseSensitive( t_o, t_key );
  return cJSON_IsString( v ) ? v->valuestring : t_def;
}

bool jBool( const cJSON * t_o, const char * t_key, bool t_def ) {

  const cJSON * v = cJSON_GetObjectItemCaseSensitive( t_o, t_key );
  return cJSON_IsBool( v ) ? cJSON_IsTrue( v ) : t_def;
}

bool jIsNum( const cJSON * t_o, const char * t_key ) { return cJSON_IsNumber( cJSON_GetObjectItemCaseSensitive( t_o, t_key ) ); }
bool jIsBool( const cJSON * t_o, const char * t_key ) { return cJSON_IsBool( cJSON_GetObjectItemCaseSensitive( t_o, t_key ) ); }
bool jIsStr( const cJSON * t_o, const char * t_key ) { return cJSON_IsString( cJSON_GetObjectItemCaseSensitive( t_o, t_key ) ); }

void jAddNum( cJSON * t_o, const char * t_key, double t_v, int t_dec ) {

  if ( isnan( t_v ) || isinf( t_v ) ) {

    cJSON_AddNullToObject( t_o, t_key );
    return;
  }
  double f = pow( 10.0, t_dec );
  cJSON_AddNumberToObject( t_o, t_key, round( t_v * f ) / f );
}

//_____________________________________________________________________________ dispatch
static void dispatch( link_t t_link, const char * t_line ) {

  cJSON * req  = cJSON_Parse( t_line );
  cJSON * resp = cJSON_CreateObject();
  if ( !cJSON_IsObject( req ) ) {

    cJSON_AddBoolToObject( resp, "ok", false );
    cJSON_AddStringToObject( resp, "err", "bad json" );
    emitTo( t_link, resp );
    cJSON_Delete( resp );
    cJSON_Delete( req );
    return;
  }
  m_lastRx[t_link] = nowMs();
  const cJSON * id = cJSON_GetObjectItem( req, "id" );
  if ( id ) {

    cJSON_AddItemToObject( resp, "id", cJSON_Duplicate( id, true ) );
  }
  const char * cmd = jStr( req, "cmd", "" );
  handler_t    h   = NULL;
  for ( int k = 0; k < m_handlerCount; ++k ) {

    if ( 0 == strcmp( m_handlers[k].cmd, cmd ) ) {

      h = m_handlers[k].h;
      break;
    }
  }
  if ( !h ) {

    cJSON_AddBoolToObject( resp, "ok", false );
    char e[96];
    snprintf( e, sizeof e, "unknown cmd: %s", cmd );
    cJSON_AddStringToObject( resp, "err", e );
  }
  else {

    ctx_t ctx = { .link = t_link, .resp = resp };
    ctx.data  = cJSON_AddObjectToObject( resp, "data" );
    bool ok   = h( req, &ctx );
    cJSON_AddBoolToObject( resp, "ok", ok );
    if ( !ok ) {

      cJSON_DeleteItemFromObject( resp, "data" );
      cJSON_AddStringToObject( resp, "err", ctx.err[0] ? ctx.err : "failed" );
    }
  }
  emitTo( t_link, resp );
  cJSON_Delete( resp );
  cJSON_Delete( req );
}

static bool m_overflow[4];

static void feed( link_t t_link, char * t_buf, size_t * t_len, const uint8_t * t_d, size_t t_n ) {

  for ( size_t k = 0; k < t_n; ++k ) {

    char c = (char)t_d[k];
    if ( '\n' == c ) {

      t_buf[*t_len] = 0;
      if ( m_overflow[t_link] ) {

        cJSON * r = cJSON_CreateObject();
        cJSON_AddBoolToObject( r, "ok", false );
        cJSON_AddStringToObject( r, "err", "line too long (max 4096 bytes)" );
        emitTo( t_link, r );
        cJSON_Delete( r );
      }
      else if ( *t_len ) {

        dispatch( t_link, t_buf );
      }
      *t_len               = 0;
      m_overflow[t_link]   = false;
    }
    else if ( '\r' != c ) {

      if ( *t_len < MAX_LINE ) {

        t_buf[( *t_len )++] = c;
      }
      else {

        m_overflow[t_link] = true;
      }
    }
  }
}

void protoInit( void ) {

  m_bleRx = xStreamBufferCreate( 4096, 1 );
}

void protoRegister( const char * t_cmd, handler_t t_h ) {

  if ( m_handlerCount < MAX_HANDLERS ) {

    m_handlers[m_handlerCount++] = ( entry_t ){ t_cmd, t_h };
  }
}

void protoFeed( link_t t_link, const uint8_t * t_data, size_t t_len ) {

  if ( LINK_BLE == t_link ) {

    xStreamBufferSend( m_bleRx, t_data, t_len, 0 );
  }
}

void protoPoll( void ) {

  uint8_t tmp[256];
  int     n;
  while ( ( n = usbLinkRead( tmp, sizeof tmp ) ) > 0 ) {

    feed( LINK_USB, m_usbLine, &m_usbLen, tmp, (size_t)n );
  }
  size_t m;
  while ( ( m = xStreamBufferReceive( m_bleRx, tmp, sizeof tmp, 0 ) ) > 0 ) {

    feed( LINK_BLE, m_bleLine, &m_bleLen, tmp, m );
  }
}

//_____________________________________________________________________________ output
static void sendLine( link_t t_link, const char * t_s, size_t t_n ) {

  if ( LINK_USB == t_link ) {

    usbLinkWrite( (const uint8_t*)t_s, t_n );
  }
  else if ( LINK_BLE == t_link ) {

    bleLinkSend( (const uint8_t*)t_s, t_n );
  }
}

static char * render( cJSON * t_msg, size_t * t_n ) {

  char * s = cJSON_PrintUnformatted( t_msg );
  if ( !s ) {

    return NULL;
  }
  size_t n = strlen( s );
  char * out = realloc( s, n + 2 );
  if ( !out ) {

    free( s );
    return NULL;
  }
  out[n]     = '\n';
  out[n + 1] = 0;
  *t_n       = n + 1;
  return out;
}

void emitTo( link_t t_link, cJSON * t_msg ) {

  if ( LINK_USB != t_link && LINK_BLE != t_link ) {

    return;
  }
  size_t n;
  char * s = render( t_msg, &n );
  if ( s ) {

    sendLine( t_link, s, n );
    free( s );
  }
}

void emit( cJSON * t_msg ) {

  bool usb = linkConnected( LINK_USB ), ble = linkConnected( LINK_BLE );
  if ( !usb && !ble ) {

    return;
  }
  size_t n;
  char * s = render( t_msg, &n );
  if ( !s ) {

    return;
  }
  if ( usb ) {

    sendLine( LINK_USB, s, n );
  }
  if ( ble ) {

    sendLine( LINK_BLE, s, n );
  }
  free( s );
}

void emitEvt( const char * t_src, cJSON * t_extra ) {

  cJSON * d = cJSON_CreateObject();
  cJSON_AddStringToObject( d, "t", "evt" );
  cJSON_AddStringToObject( d, "src", t_src );
  if ( t_extra ) {

    cJSON * it = t_extra->child;
    while ( it ) {

      cJSON * next = it->next;
      cJSON_DetachItemViaPointer( t_extra, it );
      cJSON_AddItemToObject( d, it->string, it );
      it = next;
    }
    cJSON_Delete( t_extra );
  }
  emit( d );
  cJSON_Delete( d );
}

void logMsg( char t_lvl, const char * t_fmt, ... ) {

  char    buf[200];
  va_list ap;
  va_start( ap, t_fmt );
  vsnprintf( buf, sizeof buf, t_fmt, ap );
  va_end( ap );
  cJSON * d = cJSON_CreateObject();
  cJSON_AddStringToObject( d, "t", "log" );
  char l[2] = { t_lvl, 0 };
  cJSON_AddStringToObject( d, "lvl", l );
  cJSON_AddStringToObject( d, "msg", buf );
  emit( d );
  cJSON_Delete( d );
}

uint32_t linkLastRx( link_t t_link ) { return m_lastRx[t_link]; }

bool linkConnected( link_t t_link ) {

  if ( LINK_USB == t_link ) {

    return usbLinkConnected();
  }
  if ( LINK_BLE == t_link ) {

    return bleLinkConnected();
  }
  return false;
}

const char * linkName( link_t t_link ) {

  switch ( t_link ) {

  case LINK_USB:   return "usb";
  case LINK_BLE:   return "ble";
  case LINK_LOCAL: return "local";
  default:         return "none";
  }
}
