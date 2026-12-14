// proto.c – Parses request lines, checks control, dispatches to the command tables and queues the response line.
// Keeps one session per link: started by any request, ended by silence (3 s) or a disconnect, which clears what the
// session forced (virtual presses, overrides, subscriptions) and lets an unsaved preview revert (PLAN §3.8d).
#include "link/proto.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "base/json.h"
#include "base/log.h"
#include "base/mem.h"
#include "caznic/limits.h"
#include "graph/runtime.h"
#include "link/cmds.h"
#include "link/configs.h"
#include "link/device.h"
#include "link/frame.h"
#include "link/telemetry.h"
#include "link/xfer.h"
#include "services/buttons.h"
#include "services/safety.h"

enum { kMaxTables = 12, kLinesPerStep = 8 };

typedef struct {
  const proto_cmd_t * cmds;
  size_t              count;
} table_t;

typedef struct {
  bool     active;
  bool     lapsed;  // ended (silence or a transport blip): the app may not know yet
  uint32_t lastMs;
} session_t;

static table_t   m_tables[kMaxTables];
static size_t    m_tableCount;
static session_t m_sessions[LINK_COUNT];
static int       m_control = -1;
static char      m_line[kLineMax];

static const char * const kLinkNames[LINK_COUNT] = { "USB", "Bluetooth" };

void protoInit( void ) {

  static const table_t kBuiltin[] = { { g_cmdSys, 0 }, { g_cmdCfg, 0 },  { g_cmdGraph, 0 },  { g_cmdLive, 0 },
                                      { g_cmdI2c, 0 }, { g_cmdDrv, 0 },  { g_cmdXfer, 0 },   { g_cmdValues, 0 },
                                      { g_cmdJ40, 0 } };
  const size_t counts[] = { g_cmdSysCount, g_cmdCfgCount, g_cmdGraphCount, g_cmdLiveCount, g_cmdI2cCount,
                            g_cmdDrvCount, g_cmdXferCount, g_cmdValuesCount, g_cmdJ40Count };
  m_tableCount = 0;
  for ( size_t k = 0; k < sizeof kBuiltin / sizeof kBuiltin[0]; ++k ) {

    m_tables[m_tableCount++] = ( table_t ){ kBuiltin[k].cmds, counts[k] };
  }
  memset( m_sessions, 0, sizeof m_sessions );
  m_control = -1;
}

void protoAddCommands( const proto_cmd_t * t_cmds, size_t t_count ) {

  if ( m_tableCount < kMaxTables ) {

    m_tables[m_tableCount++] = ( table_t ){ t_cmds, t_count };
  }
}

static const proto_cmd_t * findCmd( const char * t_name ) {

  for ( size_t t = 0; t < m_tableCount; ++t ) {

    for ( size_t k = 0; k < m_tables[t].count; ++k ) {

      if ( 0 == strcmp( m_tables[t].cmds[k].cmd, t_name ) ) {

        return &m_tables[t].cmds[k];
      }
    }
  }
  return NULL;
}

// ---------------------------------------------------------------- sessions

bool protoSessionActive( hal_link_t t_link ) { return t_link < LINK_COUNT && m_sessions[t_link].active; }

int protoControlLink( void ) { return m_control; }

bool protoAnySession( void ) {

  for ( int l = 0; l < LINK_COUNT; ++l ) {

    if ( m_sessions[l].active ) {

      return true;
    }
  }
  return false;
}

static void touchSession( hal_link_t t_link ) {

  if ( !m_sessions[t_link].active ) {

    m_sessions[t_link].active = true;
    safetySetLinked( true );
  }
  m_sessions[t_link].lastMs = halNowMs();
  deviceNoteActivity();
}

static void sendEvent( hal_link_t t_link, const char * t_line ) { frameSend( t_link, FRAME_EVT, t_line, strlen( t_line ) ); }

bool protoHello( hal_link_t t_link, bool t_control ) {

  touchSession( t_link );
  if ( t_control ) {

    if ( m_control >= 0 && m_control != (int)t_link ) {

      sendEvent( (hal_link_t)m_control, "{\"t\":\"evt\",\"k\":\"session\",\"what\":\"control_lost\"}" );
    }
    m_control = (int)t_link;
    configsSessionBack();
  }
  return m_control == (int)t_link;
}

static void endSession( hal_link_t t_link ) {

  bool hadControl            = m_control == (int)t_link;
  m_sessions[t_link].active = false;
  m_control                 = hadControl ? -1 : m_control;
  telemetryDrop( t_link );
  frameReset( t_link );
  buttonsVirtualClear();
  runtimeOverrideClear( NULL );
  safetySetLinked( protoAnySession() );
  configsSessionLost( hadControl || !protoAnySession() );
  logWrite( HAL_LOG_INFO, "%s link lost", kLinkNames[t_link] );
}

static void checkSessions( void ) {

  uint32_t now = halNowMs();
  for ( int l = 0; l < LINK_COUNT; ++l ) {

    session_t * s = &m_sessions[l];
    bool connected = halLinkConnected( (hal_link_t)l );
    if ( s->active && ( !connected || now - s->lastMs > kSessionTimeoutMs ) ) {

      // Also after a disconnect: USB reports one for a few missing start-of-frame packets while the host keeps the
      // port open, so the app may never notice. A real new connection starts with hello and gets no notice.
      endSession( (hal_link_t)l );
      s->lapsed = true;
    }
  }
}

// ---------------------------------------------------------------- responses

static void sendResponse( hal_link_t t_link, cJSON * t_resp ) {

  char * text = jsonPrint( t_resp );
  size_t len  = text ? strlen( text ) : 0;
  if ( text && len + 1 > kLineMax ) {

    cJSON * req = cJSON_DetachItemFromObjectCaseSensitive( t_resp, "req" );
    memFree( text );
    cJSON * fail = cJSON_CreateObject();
    if ( req ) {

      cJSON_AddItemToObject( fail, "req", req );
    }
    cJSON_AddFalseToObject( fail, "ok" );
    cJSON * err = cJSON_AddObjectToObject( fail, "err" );
    cJSON_AddStringToObject( err, "code", "too_large" );
    cJSON_AddStringToObject( err, "msg", "The result does not fit into one protocol line" );
    text = jsonPrint( fail );
    len  = text ? strlen( text ) : 0;
    cJSON_Delete( fail );
  }
  if ( text ) {

    frameSend( t_link, FRAME_RESP, text, len );
  }
  memFree( text );
}

static void respond( proto_req_t * t_req, const cJSON * t_reqNo, err_t t_err ) {

  cJSON * resp = cJSON_CreateObject();
  if ( cJSON_IsNumber( t_reqNo ) ) {

    cJSON_AddNumberToObject( resp, "req", t_reqNo->valuedouble );
  }
  if ( ERR_OK == t_err ) {

    cJSON_AddTrueToObject( resp, "ok" );
    cJSON_AddItemToObject( resp, "r", t_req->r ? t_req->r : cJSON_CreateObject() );
    t_req->r = NULL;
  }
  else {

    cJSON_AddFalseToObject( resp, "ok" );
    cJSON * err = cJSON_AddObjectToObject( resp, "err" );
    cJSON_AddStringToObject( err, "code", errName( t_err ) );
    cJSON_AddStringToObject( err, "msg", t_req->msg[0] ? t_req->msg : errName( t_err ) );
    if ( t_req->details ) {

      cJSON_AddItemToObject( err, "details", t_req->details );
      t_req->details = NULL;
    }
  }
  sendResponse( t_req->link, resp );
  cJSON_Delete( resp );
}

static err_t dispatch( proto_req_t * t_req ) {

  const char * name = jsonStr( t_req->args, "cmd", NULL );
  if ( !name ) {

    return protoFail( t_req, ERR_BAD_ARGS, "\"cmd\" is missing" );
  }
  const proto_cmd_t * cmd = findCmd( name );
  if ( !cmd ) {

    return protoFail( t_req, ERR_UNKNOWN_CMD, "Unknown command \"%.40s\"", name );
  }
  if ( ( cmd->flags & PROTO_CONTROL ) && m_control >= 0 && m_control != (int)t_req->link ) {

    return protoFail( t_req, ERR_BUSY, "Another app has control of the device" );
  }
  err_t err = cmd->fn( t_req );
  if ( ERR_INTERNAL == err || ERR_NO_MEMORY == err ) {

    logWrite( HAL_LOG_ERROR, "%s failed: %s", name, t_req->msg[0] ? t_req->msg : errName( err ) );
  }
  return err;
}

void protoHandleLine( hal_link_t t_link, const char * t_line, size_t t_len ) {

  proto_req_t req;
  memset( &req, 0, sizeof req );
  req.link     = t_link;
  cJSON * args = jsonParse( t_line, t_len );
  req.args     = args;
  // A request on a link whose session ended (silence or a disconnect): the app still thinks it holds control and telemetry, which
  // it does not any more. Tell it before the answer, so it says hello again before the unsaved preview reverts.
  bool lapsed = m_sessions[t_link].lapsed && !m_sessions[t_link].active;
  m_sessions[t_link].lapsed = false;
  touchSession( t_link );
  if ( lapsed && !( cJSON_IsObject( args ) && 0 == strcmp( jsonStr( args, "cmd", "" ), "hello" ) ) ) {

    sendEvent( t_link, "{\"t\":\"evt\",\"k\":\"session\",\"what\":\"expired\"}" );
    logWrite( HAL_LOG_INFO, "%s link back after a silence: the app was asked to say hello again", kLinkNames[t_link] );
  }
  err_t err = ERR_BAD_JSON;
  if ( cJSON_IsObject( args ) ) {

    req.r = cJSON_CreateObject();
    err   = dispatch( &req );
  }
  else {

    protoFail( &req, ERR_BAD_JSON, "The request is not a JSON object" );
  }
  respond( &req, cJSON_GetObjectItemCaseSensitive( args, "req" ), err );
  // A slow command (drv.test, a scan on a stuck bus) keeps the app's pings waiting in the input: the session counts
  // as heard from until the answer is out, so the next check does not end it and drop the answer.
  m_sessions[t_link].lastMs = halNowMs();
  cJSON_Delete( req.r );
  cJSON_Delete( req.details );
  cJSON_Delete( args );
}

void protoStep( void ) {

  for ( int l = 0; l < LINK_COUNT; ++l ) {

    for ( int k = 0; k < kLinesPerStep; ++k ) {

      bool   overlong = false;
      size_t n        = frameRxLine( (hal_link_t)l, m_line, sizeof m_line, &overlong );
      if ( overlong ) {

        static const char kTooLong[] = "{\"ok\":false,\"err\":{\"code\":\"too_large\",\"msg\":\"A request line is longer "
                                       "than 2048 bytes\"}}";
        frameSend( (hal_link_t)l, FRAME_RESP, kTooLong, sizeof kTooLong - 1 );
      }
      if ( !n ) {

        break;
      }
      protoHandleLine( (hal_link_t)l, m_line, n );
    }
  }
  checkSessions();
}

// ---------------------------------------------------------------- helpers

err_t protoFail( proto_req_t * t_req, err_t t_err, const char * t_fmt, ... ) {

  va_list ap;
  va_start( ap, t_fmt );
  vsnprintf( t_req->msg, sizeof t_req->msg, t_fmt, ap );
  va_end( ap );
  return t_err;
}

void protoSetResult( proto_req_t * t_req, cJSON * t_r ) {

  cJSON_Delete( t_req->r );
  t_req->r = t_r;
}

void protoSetDetails( proto_req_t * t_req, cJSON * t_details ) {

  cJSON_Delete( t_req->details );
  t_req->details = t_details;
}

bool protoOptStr( proto_req_t * t_req, const char * t_key, const char ** t_out ) {

  const cJSON * it = cJSON_GetObjectItemCaseSensitive( t_req->args, t_key );
  if ( !it ) {

    return true;
  }
  if ( !cJSON_IsString( it ) ) {

    protoFail( t_req, ERR_BAD_ARGS, "\"%s\" must be a string", t_key );
    return false;
  }
  *t_out = it->valuestring;
  return true;
}

bool protoArgStr( proto_req_t * t_req, const char * t_key, const char ** t_out ) {

  if ( !cJSON_GetObjectItemCaseSensitive( t_req->args, t_key ) ) {

    protoFail( t_req, ERR_BAD_ARGS, "\"%s\" is missing", t_key );
    return false;
  }
  return protoOptStr( t_req, t_key, t_out );
}

bool protoOptNum( proto_req_t * t_req, const char * t_key, double t_min, double t_max, double * t_out ) {

  const cJSON * it = cJSON_GetObjectItemCaseSensitive( t_req->args, t_key );
  if ( !it ) {

    return true;
  }
  if ( !cJSON_IsNumber( it ) || !( it->valuedouble >= t_min && it->valuedouble <= t_max ) ) {

    protoFail( t_req, ERR_BAD_ARGS, "\"%s\" must be a number from %g to %g", t_key, t_min, t_max );
    return false;
  }
  *t_out = it->valuedouble;
  return true;
}

bool protoArgNum( proto_req_t * t_req, const char * t_key, double t_min, double t_max, double * t_out ) {

  if ( !cJSON_GetObjectItemCaseSensitive( t_req->args, t_key ) ) {

    protoFail( t_req, ERR_BAD_ARGS, "\"%s\" is missing", t_key );
    return false;
  }
  return protoOptNum( t_req, t_key, t_min, t_max, t_out );
}

bool protoOptBool( proto_req_t * t_req, const char * t_key, bool * t_out ) {

  const cJSON * it = cJSON_GetObjectItemCaseSensitive( t_req->args, t_key );
  if ( !it ) {

    return true;
  }
  if ( !cJSON_IsBool( it ) ) {

    protoFail( t_req, ERR_BAD_ARGS, "\"%s\" must be true or false", t_key );
    return false;
  }
  *t_out = cJSON_IsTrue( it );
  return true;
}

bool protoArgBool( proto_req_t * t_req, const char * t_key, bool * t_out ) {

  if ( !cJSON_GetObjectItemCaseSensitive( t_req->args, t_key ) ) {

    protoFail( t_req, ERR_BAD_ARGS, "\"%s\" is missing", t_key );
    return false;
  }
  return protoOptBool( t_req, t_key, t_out );
}

bool protoArgX( proto_req_t * t_req, uint32_t * t_x ) {

  if ( !xferHandleArg( t_req->args, t_x ) ) {

    protoFail( t_req, ERR_BAD_ARGS, "\"x\" must be a transfer handle from xfer.put" );
    return false;
  }
  return true;
}

bool protoBudgetAdd( cJSON * t_array, cJSON * t_item, size_t t_budget, size_t * t_used ) {

  char * text = jsonPrint( t_item );
  size_t n    = text ? strlen( text ) + 1 : t_budget + 1;
  memFree( text );
  if ( *t_used + n > t_budget ) {

    cJSON_Delete( t_item );
    return false;
  }
  *t_used += n;
  cJSON_AddItemToArray( t_array, t_item );
  return true;
}
