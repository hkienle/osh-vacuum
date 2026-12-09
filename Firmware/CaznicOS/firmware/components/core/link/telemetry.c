// telemetry.c – Frames the device sends on its own. Values are read under the runtime lock into a fixed line buffer
// (no allocation per frame). A map that does not fit one value frame is sent in parts that rotate ("o" = offset), so
// a slow link still sees every port. Maps longer than one line are cut and flagged `truncated`.
#include "link/telemetry.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "base/codec.h"
#include "base/events.h"
#include "base/json.h"
#include "base/mem.h"
#include "caznic/limits.h"
#include "driver/drv_model.h"
#include "driver/drv_node.h"
#include "graph/runtime.h"
#include "link/configs.h"
#include "link/device.h"
#include "link/frame.h"
#include "link/proto.h"
#include "services/battery.h"
#include "services/brush.h"
#include "services/i2cbus.h"
#include "services/leds.h"
#include "services/motor.h"
#include "services/ntc.h"
#include "services/rails.h"
#include "services/safety.h"

enum { kMapBudget = 1850, kReadBudget = 1850, kDispMax = 4, kValueText = 320, kStatsWindowMs = 1000 };

typedef struct {
  uint16_t node;
  int16_t  port;  // ≥ 0: output index; < 0: input -(port + 1)
} map_ent_t;

typedef struct {
  bool      on;
  cJSON *   spec;  // the requested list, NULL = "*"
  map_ent_t map[kTelemetryMapMax];
  uint16_t  mapLen;
  bool      truncated;
  uint16_t  valOffset;
  uint32_t  valMs, sysMs;
  uint32_t  nextVal, nextSys, nextMirror;
  bool      leds, disp;
  bool      ledSent;
  uint32_t  ledCrc;
  uint32_t  dispCrc[kDispMax];
} sub_t;

static sub_t    m_subs[LINK_COUNT];
static uint32_t m_seenGen;
static uint32_t m_noteGen;
static char     m_noteBy[16];
static int      m_noteCause = -1;
static char     m_buf[kLineMax];
static uint32_t m_px[kMaxLedPixels];
static uint32_t m_tickMaxPrev;
static uint32_t m_windowAtMs;

void telemetryInit( void ) {

  telemetryShutdown();
  m_seenGen     = 0;
  m_noteGen     = 0;
  m_noteCause   = -1;
  m_tickMaxPrev = 0;
  m_windowAtMs  = halNowMs();
}

void telemetryShutdown( void ) {

  for ( int l = 0; l < LINK_COUNT; ++l ) {

    telemetryDrop( (hal_link_t)l );
  }
}

void telemetryDrop( hal_link_t t_link ) {

  cJSON_Delete( m_subs[t_link].spec );
  memset( &m_subs[t_link], 0, sizeof m_subs[t_link] );
}

void telemetryNoteLoad( uint32_t t_gen, const char * t_by, int t_causeLink ) {

  m_noteGen   = t_gen;
  m_noteCause = t_causeLink;
  strCopy( m_noteBy, sizeof m_noteBy, t_by );
}

// ---------------------------------------------------------------- maps

static const char * portId( const node_ctx_t * t_n, int16_t t_port ) {

  return t_port >= 0 ? t_n->desc->outputs[t_port].id : t_n->desc->inputs[-t_port - 1].id;
}

static size_t keyLen( const graph_t * t_g, const map_ent_t * t_e ) {

  const node_ctx_t * n = &t_g->nodes[t_e->node];
  return strlen( n->id ) + strlen( portId( n, t_e->port ) ) + 4;  // quotes, dot, comma
}

// Adds an entry if the map stays within one line; false otherwise.
static bool pushEntry( sub_t * t_s, const graph_t * t_g, uint16_t t_node, int16_t t_port, size_t * t_used ) {

  map_ent_t e = { t_node, t_port };
  size_t    n = keyLen( t_g, &e );
  if ( t_s->mapLen >= kTelemetryMapMax || *t_used + n > kMapBudget ) {

    t_s->truncated = true;
    return false;
  }
  t_s->map[t_s->mapLen++] = e;
  *t_used += n;
  return true;
}

// "*": every output of every node, plus the inputs marked live (what the dashboard's display blocks show).
static void resolveAll( sub_t * t_s, const graph_t * t_g ) {

  size_t used = 0;
  for ( uint16_t k = 0; k < t_g->count; ++k ) {

    const node_desc_t * d = t_g->nodes[k].desc;
    for ( uint8_t o = 0; o < d->outCount; ++o ) {

      if ( !pushEntry( t_s, t_g, k, (int16_t)o, &used ) ) {

        return;
      }
    }
    for ( uint8_t i = 0; i < d->inCount; ++i ) {

      if ( d->inputs[i].live && !pushEntry( t_s, t_g, k, (int16_t)( -i - 1 ), &used ) ) {

        return;
      }
    }
  }
}

// "node.port" → entry; false when the node or port does not exist.
static bool findPort( const graph_t * t_g, const char * t_key, map_ent_t * t_out ) {

  const char * dot = strchr( t_key, '.' );
  char         node[kIdMax + 1];
  size_t       n = dot ? (size_t)( dot - t_key ) : 0;
  if ( !t_g || !dot || n > kIdMax ) {

    return false;
  }
  memcpy( node, t_key, n );
  node[n] = 0;
  int k   = graphFindNode( t_g, node );
  int out = k >= 0 ? graphOutputIndex( &t_g->nodes[k], dot + 1 ) : -1;
  int in  = k >= 0 && out < 0 ? graphInputIndex( &t_g->nodes[k], dot + 1 ) : -1;
  *t_out  = ( map_ent_t ){ (uint16_t)k, (int16_t)( out >= 0 ? out : -in - 1 ) };
  return out >= 0 || in >= 0;
}

// Resolves a port list; with t_strict an unknown port is an error (sub.set), else it is skipped (after a swap).
static err_t resolveList( sub_t * t_s, const graph_t * t_g, const cJSON * t_spec, bool t_strict, char * t_msg, size_t t_size ) {

  size_t        used = 0;
  const cJSON * it;
  cJSON_ArrayForEach( it, t_spec ) {

    map_ent_t e;
    if ( !cJSON_IsString( it ) || !findPort( t_g, it->valuestring, &e ) ) {

      if ( t_strict ) {

        snprintf( t_msg, t_size, "No port \"%.40s\" in the running graph", cJSON_IsString( it ) ? it->valuestring : "?" );
        return ERR_NOT_FOUND;
      }
      continue;
    }
    pushEntry( t_s, t_g, e.node, e.port, &used );
  }
  return ERR_OK;
}

static err_t resolve( sub_t * t_s, const graph_t * t_g, bool t_strict, char * t_msg, size_t t_size ) {

  t_s->mapLen    = 0;
  t_s->truncated = false;
  t_s->valOffset = 0;
  memset( t_s->dispCrc, 0, sizeof t_s->dispCrc );
  if ( !t_g ) {

    return ERR_OK;
  }
  if ( !t_s->spec ) {

    resolveAll( t_s, t_g );
    return ERR_OK;
  }
  return resolveList( t_s, t_g, t_s->spec, t_strict, t_msg, t_size );
}

static cJSON * mapJson( const sub_t * t_s, const graph_t * t_g ) {

  cJSON * arr = cJSON_CreateArray();
  char    key[2 * kIdMax + 2];
  for ( uint16_t k = 0; t_g && k < t_s->mapLen; ++k ) {

    const node_ctx_t * n = &t_g->nodes[t_s->map[k].node];
    snprintf( key, sizeof key, "%s.%s", n->id, portId( n, t_s->map[k].port ) );
    cJSON_AddItemToArray( arr, cJSON_CreateString( key ) );
  }
  return arr;
}

// ---------------------------------------------------------------- sub.set and live.read

static uint32_t periodMs( uint32_t t_hz, uint32_t t_max ) { return t_hz ? 1000u / ( t_hz < t_max ? t_hz : t_max ) : 0; }

static err_t checkSpec( const cJSON * t_ports, char * t_msg, size_t t_size ) {

  if ( !t_ports || ( cJSON_IsString( t_ports ) && 0 == strcmp( t_ports->valuestring, "*" ) ) || cJSON_IsArray( t_ports ) ) {

    return ERR_OK;
  }
  snprintf( t_msg, t_size, "\"ports\" must be \"*\" or a list of \"node.port\"" );
  return ERR_BAD_ARGS;
}

err_t telemetrySubscribe( hal_link_t t_link, const cJSON * t_ports, uint32_t t_hz, uint32_t t_sysHz, bool t_leds,
                          bool t_disp, cJSON * t_r, char * t_msg, size_t t_size ) {

  err_t err = checkSpec( t_ports, t_msg, t_size );
  if ( ERR_OK != err ) {

    return err;
  }
  telemetryDrop( t_link );
  sub_t * s = &m_subs[t_link];
  s->spec   = cJSON_IsArray( t_ports ) ? cJSON_Duplicate( t_ports, true ) : NULL;
  runtimeLock();
  const graph_t * g = runtimeGraph();
  err               = resolve( s, g, true, t_msg, t_size );
  cJSON * map       = ERR_OK == err ? mapJson( s, g ) : NULL;
  runtimeUnlock();
  if ( ERR_OK != err ) {

    telemetryDrop( t_link );
    return err;
  }
  s->on    = true;
  s->valMs = periodMs( t_hz, LINK_BLE == t_link ? kValHzMaxBle : kValHzMaxUsb );
  s->sysMs = periodMs( t_sysHz, kSysHzMax );
  s->leds  = t_leds;
  s->disp  = t_disp;
  cJSON_AddNumberToObject( t_r, "g", runtimeGeneration() );
  cJSON_AddItemToObject( t_r, "map", map );
  if ( s->truncated ) {

    cJSON_AddTrueToObject( t_r, "truncated" );
  }
  return ERR_OK;
}

static void valueOf( const graph_t * t_g, const map_ent_t * t_e, jbuf_t * t_b ) {

  node_ctx_t * n = (node_ctx_t *)&t_g->nodes[t_e->node];
  jbufValue( t_b, t_e->port >= 0 ? &n->out[t_e->port] : nodeIn( n, (uint8_t)( -t_e->port - 1 ) ) );
}

err_t telemetryRead( const cJSON * t_ports, cJSON * t_r, char * t_msg, size_t t_size ) {

  static sub_t s;  // link task only; too big for the stack of a small task
  err_t        err = checkSpec( t_ports, t_msg, t_size );
  if ( ERR_OK != err ) {

    return err;
  }
  memset( &s, 0, sizeof s );
  s.spec = cJSON_IsArray( t_ports ) ? (cJSON *)t_ports : NULL;
  runtimeLock();
  const graph_t * g = runtimeGraph();
  err               = resolve( &s, g, true, t_msg, t_size );
  cJSON * v         = cJSON_CreateObject();
  size_t  used      = 0;
  for ( uint16_t k = 0; ERR_OK == err && k < s.mapLen; ++k ) {

    char               text[kValueText];
    char               key[2 * kIdMax + 2];
    jbuf_t             b;
    const node_ctx_t * n = &g->nodes[s.map[k].node];
    jbufInit( &b, text, sizeof text );
    valueOf( g, &s.map[k], &b );
    snprintf( key, sizeof key, "%s.%s", n->id, portId( n, s.map[k].port ) );
    used += strlen( key ) + b.len + 4;
    if ( used > kReadBudget ) {

      cJSON_AddTrueToObject( t_r, "truncated" );
      break;
    }
    cJSON_AddItemToObject( v, key, jsonParse( text, b.len ) );
  }
  runtimeUnlock();
  cJSON_AddNumberToObject( t_r, "g", runtimeGeneration() );
  cJSON_AddItemToObject( t_r, "v", v );
  return err;
}

// ---------------------------------------------------------------- value frames

// One value frame starting at map entry t_from; returns its length and the next entry in *t_next.
static size_t buildVal( const sub_t * t_s, const graph_t * t_g, uint16_t t_from, uint16_t * t_next ) {

  jbuf_t b;
  jbufInit( &b, m_buf, sizeof m_buf - 1 );
  jbufPrintf( &b, "{\"t\":\"val\",\"g\":%lu,\"ms\":%lu", (unsigned long)t_g->gen, (unsigned long)halNowMs() );
  if ( t_from ) {

    jbufPrintf( &b, ",\"o\":%u", t_from );
  }
  jbufRaw( &b, ",\"v\":[" );
  uint16_t k = t_from;
  for ( ; k < t_s->mapLen; ++k ) {

    char   text[kValueText];
    jbuf_t one;
    jbufInit( &one, text, sizeof text );
    valueOf( t_g, &t_s->map[k], &one );
    if ( b.len + one.len + 4 > b.cap ) {

      break;
    }
    jbufRaw( &b, k > t_from ? "," : "" );
    jbufRaw( &b, text );
  }
  jbufRaw( &b, "]}" );
  *t_next = k >= t_s->mapLen ? 0 : k;
  return b.overflow ? 0 : b.len;
}

static void sendVal( hal_link_t t_link, sub_t * t_s ) {

  uint16_t next = 0;
  size_t   n    = 0;
  runtimeLock();
  const graph_t * g = runtimeGraph();
  if ( g && g->gen == m_seenGen ) {

    n = buildVal( t_s, g, t_s->valOffset < t_s->mapLen ? t_s->valOffset : 0, &next );
  }
  runtimeUnlock();
  if ( n && frameSend( t_link, FRAME_VAL, m_buf, n ) ) {

    t_s->valOffset = next;
  }
}

// ---------------------------------------------------------------- sys frames

static void sysSafety( jbuf_t * t_b ) {

  uint32_t faults = safetyFaults();
  jbufRaw( t_b, ",\"safety\":{\"state\":" );
  jbufString( t_b, safetyStateName() );
  jbufRaw( t_b, ",\"faults\":[" );
  bool first = true;
  for ( int f = 0; f < FAULT_COUNT; ++f ) {

    if ( faults & ( 1u << f ) ) {

      jbufRaw( t_b, first ? "" : "," );
      jbufString( t_b, safetyFaultName( (safety_fault_t)f ) );
      first = false;
    }
  }
  jbufPrintf( t_b, "],\"armed\":%s,\"stopped\":%s}", safetyArmed() ? "true" : "false", safetyStopped() ? "true" : "false" );
}

static void jbufOptFloat( jbuf_t * t_b, bool t_valid, float t_v ) { jbufFloat( t_b, t_valid ? t_v : NAN ); }

static void sysMeasurements( jbuf_t * t_b ) {

  battery_t bat;
  float     ntc = 0, chip = 0;
  batteryGet( &bat );
  bool ntcOk  = ntcTempC( &ntc );
  bool chipOk = ntcChipC( &chip );
  jbufRaw( t_b, ",\"bat\":{\"v\":" );
  jbufOptFloat( t_b, bat.valid, bat.voltage );
  jbufRaw( t_b, ",\"i\":" );
  jbufOptFloat( t_b, bat.valid, bat.current );
  jbufPrintf( t_b, "%s%s%s", bat.valid ? ",\"src\":\"" : "", bat.valid ? ( bat.onBattery ? "bat" : "usb" ) : "",
              bat.valid ? "\"" : "" );
  if ( bat.valid && bat.onBattery ) {

    jbufRaw( t_b, ",\"soc\":" );
    jbufFloat( t_b, isfinite( bat.soc ) ? roundf( bat.soc * 10.0f ) / 10.0f : NAN );
    if ( bat.cells ) {

      jbufPrintf( t_b, ",\"cells\":%u", (unsigned)bat.cells );
    }
  }
  jbufRaw( t_b, "},\"temp\":{\"ntc\":" );
  jbufOptFloat( t_b, ntcOk, ntc );
  jbufRaw( t_b, ",\"chip\":" );
  jbufOptFloat( t_b, chipOk, chip );
  jbufRaw( t_b, ",\"ina\":" );
  jbufOptFloat( t_b, bat.valid, bat.dieC );
  jbufRaw( t_b, "}" );
}

size_t telemetrySysFrame( char * t_buf, size_t t_cap ) {

  uint32_t lastUs, maxUs;
  jbuf_t   b;
  runtimeTickStats( &lastUs, &maxUs );
  jbufInit( &b, t_buf, t_cap );
  jbufPrintf( &b, "{\"t\":\"sys\",\"ms\":%lu,\"cfg\":", (unsigned long)halNowMs() );
  if ( configsActive()[0] ) {

    jbufString( &b, configsActive() );
  }
  else {

    jbufRaw( &b, "null" );
  }
  jbufPrintf( &b, ",\"preview\":%s,\"safe_mode\":%s", configsPreview() ? "true" : "false", deviceSafeMode() ? "true" : "false" );
  sysSafety( &b );
  jbufRaw( &b, ",\"motor\":" );
  jbufString( &b, motorStateName( motorState() ) );
  jbufPrintf( &b, ",\"rails\":{\"3v3\":%s,\"5v\":%s,\"mot\":%s,\"brush\":%s}", railsOn( RAIL_3V3_EXT ) ? "true" : "false",
              railsOn( RAIL_5V_EXT ) ? "true" : "false", motorPowered() ? "true" : "false", brushOn() ? "true" : "false" );
  sysMeasurements( &b );
  jbufPrintf( &b, ",\"tick_us\":%lu,\"tick_max_us\":%lu,\"i2c_err\":%lu}", (unsigned long)lastUs,
              (unsigned long)( maxUs > m_tickMaxPrev ? maxUs : m_tickMaxPrev ), (unsigned long)i2cbusErrors() );
  return b.overflow ? 0 : b.len;
}

// ---------------------------------------------------------------- mirrors

static void sendLeds( hal_link_t t_link, sub_t * t_s ) {

  uint16_t n   = ledsSnapshot( m_px, kMaxLedPixels );
  uint32_t crc = codecCrc32( n, m_px, n * sizeof m_px[0] );
  if ( t_s->ledSent && crc == t_s->ledCrc ) {

    return;
  }
  jbuf_t b;
  jbufInit( &b, m_buf, sizeof m_buf - 1 );
  jbufRaw( &b, "{\"t\":\"led\",\"px\":\"" );
  for ( uint16_t k = 0; k < n; ++k ) {

    jbufPrintf( &b, "%06lX", (unsigned long)( m_px[k] & 0xFFFFFF ) );
  }
  jbufRaw( &b, "\"}" );
  if ( !b.overflow && frameSend( t_link, FRAME_SYS, m_buf, b.len ) ) {

    t_s->ledSent = true;
    t_s->ledCrc  = crc;
  }
}

static bool isDriverDisplay( const node_ctx_t * t_n ) {

  const drv_model_t * m = t_n->entry->isDriver ? t_n->entry->model : NULL;
  return m && m->isDisplay;
}

// Pixel frame of a node with a mirror hook into m_buf: the row width and RRGGBB per pixel, row by row.
static size_t buildPixels( node_ctx_t * t_n ) {

  uint8_t  width = 0;
  uint16_t n     = t_n->entry->vt->mirror( t_n, m_px, kMaxLedPixels, &width );
  jbuf_t   b;
  jbufInit( &b, m_buf, sizeof m_buf - 1 );
  jbufRaw( &b, "{\"t\":\"disp\",\"node\":" );
  jbufString( &b, t_n->id );
  jbufPrintf( &b, ",\"w\":%u,\"px\":\"", (unsigned)width );
  for ( uint16_t k = 0; k < n; ++k ) {

    jbufPrintf( &b, "%06lX", (unsigned long)( m_px[k] & 0xFFFFFF ) );
  }
  jbufRaw( &b, "\"}" );
  return b.overflow || !n || !width ? 0 : b.len;
}

// Display frame of a driver display into m_buf: what it shows as UI state (services/screens.h), which the app draws
// with the same renderer.
static size_t buildView( node_ctx_t * t_n ) {

  static scr_view_t view;
  if ( !drvNodeView( t_n, &view ) ) {

    return 0;
  }
  cJSON * ui = scrViewToJson( &view );
  jbuf_t  b;
  jbufInit( &b, m_buf, sizeof m_buf - 1 );
  jbufRaw( &b, "{\"t\":\"disp\",\"node\":" );
  jbufString( &b, t_n->id );
  jbufRaw( &b, ",\"ui\":" );
  size_t head = b.len;
  bool   ok   = ui && !b.overflow &&
                cJSON_PrintPreallocated( ui, m_buf + head, (int)( sizeof m_buf - 2 - head ), false );
  cJSON_Delete( ui );
  if ( !ok ) {

    return 0;
  }
  size_t n   = head + strlen( m_buf + head );
  m_buf[n++] = '}';
  m_buf[n]   = '\0';
  return n;
}

static void sendDisplays( hal_link_t t_link, sub_t * t_s ) {

  uint8_t shown = 0;
  runtimeLock();
  graph_t * g = (graph_t *)runtimeGraph();
  for ( uint16_t k = 0; g && k < g->count && shown < kDispMax; ++k ) {

    node_ctx_t * node   = &g->nodes[k];
    bool         pixels = NULL != node->entry->vt->mirror;
    if ( !pixels && !isDriverDisplay( node ) ) {

      continue;
    }
    size_t   n   = pixels ? buildPixels( node ) : buildView( node );
    uint32_t crc = codecCrc32( 1, m_buf, n );
    if ( n && crc != t_s->dispCrc[shown] && frameSend( t_link, FRAME_SYS, m_buf, n ) ) {

      t_s->dispCrc[shown] = crc;
    }
    shown++;
  }
  runtimeUnlock();
}

// ---------------------------------------------------------------- events

static void eventErr( jbuf_t * t_b, const event_t * t_e ) {

  if ( !t_e->errCode[0] ) {

    return;
  }
  jbufRaw( t_b, ",\"err\":{\"seq\":" );
  jbufString( t_b, t_e->errSeq );
  jbufRaw( t_b, ",\"op\":" );
  jbufString( t_b, t_e->errOp );
  jbufRaw( t_b, ",\"code\":" );
  jbufString( t_b, t_e->errCode );
  jbufRaw( t_b, ",\"msg\":" );
  jbufString( t_b, t_e->msg );
  jbufRaw( t_b, "}" );
}

static void eventField( jbuf_t * t_b, const char * t_key, const char * t_value ) {

  if ( t_value[0] ) {

    jbufPrintf( t_b, ",\"%s\":", t_key );
    jbufString( t_b, t_value );
  }
}

// Formats an event; false for kinds that are not sent.
static bool formatEvent( const event_t * t_e, jbuf_t * t_b ) {

  static const char * const kKinds[EVT_KIND_COUNT] = { "node", "safety", "motor", "button", "graph.changed",
                                                       "cfg.changed", "catalog.changed", "session", "log", "warning" };
  if ( t_e->kind >= EVT_KIND_COUNT || EVT_GRAPH_CHANGED == t_e->kind || EVT_SESSION == t_e->kind ) {

    return false;  // generated by telemetry and proto directly
  }
  jbufPrintf( t_b, "{\"t\":\"evt\",\"k\":\"%s\"", kKinds[t_e->kind] );
  switch ( t_e->kind ) {

    case EVT_NODE: eventField( t_b, "node", t_e->a ); eventField( t_b, "state", t_e->b ); eventErr( t_b, t_e ); break;
    case EVT_SAFETY:
      eventField( t_b, "what", t_e->a );
      eventField( t_b, "fault", t_e->b );
      jbufPrintf( t_b, ",\"on\":%s", t_e->n1 ? "true" : "false" );
      break;
    case EVT_MOTOR: eventField( t_b, "state", t_e->a ); break;
    case EVT_BUTTON:
      eventField( t_b, "btn", t_e->a );
      jbufPrintf( t_b, ",\"down\":%s,\"virtual\":%s", t_e->n1 ? "true" : "false", t_e->n2 ? "true" : "false" );
      break;
    case EVT_CFG_CHANGED:
      eventField( t_b, "what", t_e->a );
      eventField( t_b, "id", t_e->b );
      jbufRaw( t_b, 0 == strcmp( t_e->a, "reverted" ) ? ",\"reverted\":true" : "" );
      break;
    case EVT_CATALOG_CHANGED: jbufPrintf( t_b, ",\"hash\":\"%08lx\"", (unsigned long)(uint32_t)t_e->n1 ); break;
    case EVT_LOG: eventField( t_b, "lvl", t_e->a ); jbufRaw( t_b, ",\"msg\":" ); jbufString( t_b, t_e->msg ); break;
    default: eventField( t_b, "what", t_e->a ); jbufPrintf( t_b, ",\"value\":%ld", (long)t_e->n1 ); break;
  }
  jbufRaw( t_b, "}" );
  return !t_b->overflow;
}

static void broadcast( const char * t_line, size_t t_len, int t_except ) {

  for ( int l = 0; l < LINK_COUNT; ++l ) {

    if ( l != t_except && protoSessionActive( (hal_link_t)l ) ) {

      frameSend( (hal_link_t)l, FRAME_EVT, t_line, t_len );
    }
  }
}

static void forwardEvents( void ) {

  event_t e;
  while ( eventsTake( &e ) ) {

    jbuf_t b;
    jbufInit( &b, m_buf, sizeof m_buf - 1 );
    if ( formatEvent( &e, &b ) ) {

      broadcast( m_buf, b.len, -1 );
    }
  }
}

// ---------------------------------------------------------------- swaps

static void announceSwap( uint32_t t_gen ) {

  bool   noted = t_gen == m_noteGen;
  jbuf_t b;
  jbufInit( &b, m_buf, sizeof m_buf - 1 );
  jbufPrintf( &b, "{\"t\":\"evt\",\"k\":\"graph.changed\",\"g\":%lu,\"by\":", (unsigned long)t_gen );
  jbufString( &b, noted ? m_noteBy : "load" );
  jbufRaw( &b, "}" );
  broadcast( m_buf, b.len, noted ? m_noteCause : -1 );
  for ( int l = 0; l < LINK_COUNT; ++l ) {

    sub_t * s = &m_subs[l];
    if ( !s->on ) {

      continue;
    }
    runtimeLock();
    const graph_t * g = runtimeGraph();
    resolve( s, g, false, NULL, 0 );
    cJSON * evt = cJSON_CreateObject();
    cJSON_AddStringToObject( evt, "t", "evt" );
    cJSON_AddStringToObject( evt, "k", "sub.map" );
    cJSON_AddNumberToObject( evt, "g", t_gen );
    cJSON_AddItemToObject( evt, "map", mapJson( s, g ) );
    runtimeUnlock();
    char * text = jsonPrint( evt );
    if ( text ) {

      frameSend( (hal_link_t)l, FRAME_EVT, text, strlen( text ) );
    }
    memFree( text );
    cJSON_Delete( evt );
  }
}

// ---------------------------------------------------------------- step

static void stepLink( hal_link_t t_link, uint32_t t_now ) {

  sub_t * s = &m_subs[t_link];
  if ( !s->on || !protoSessionActive( t_link ) ) {

    return;
  }
  if ( s->valMs && (int32_t)( t_now - s->nextVal ) >= 0 && !frameValBusy( t_link ) ) {

    s->nextVal = t_now + s->valMs;
    sendVal( t_link, s );
  }
  if ( s->sysMs && (int32_t)( t_now - s->nextSys ) >= 0 ) {

    s->nextSys = t_now + s->sysMs;
    size_t n   = telemetrySysFrame( m_buf, sizeof m_buf - 1 );
    if ( n ) {

      frameSend( t_link, FRAME_SYS, m_buf, n );
    }
  }
  if ( ( s->leds || s->disp ) && (int32_t)( t_now - s->nextMirror ) >= 0 ) {

    s->nextMirror = t_now + kMirrorMinMs;
    if ( s->leds ) {

      sendLeds( t_link, s );
    }
    if ( s->disp ) {

      sendDisplays( t_link, s );
    }
  }
}

static void stepStats( uint32_t t_now ) {

  if ( t_now - m_windowAtMs < kStatsWindowMs ) {

    return;
  }
  uint32_t lastUs, maxUs;
  runtimeTickStats( &lastUs, &maxUs );
  m_tickMaxPrev = maxUs;
  m_windowAtMs  = t_now;
  runtimeTickStatsReset();
}

void telemetryStep( void ) {

  uint32_t now = halNowMs();
  forwardEvents();
  uint32_t gen = runtimeGeneration();
  if ( gen != m_seenGen ) {

    m_seenGen = gen;
    announceSwap( gen );
  }
  for ( int l = 0; l < LINK_COUNT; ++l ) {

    stepLink( (hal_link_t)l, now );
  }
  stepStats( now );
}
