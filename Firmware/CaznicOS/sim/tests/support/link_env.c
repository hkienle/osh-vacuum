// link_env.c – Captures the TX bytes of each link into lines (malloc, outside the core's memory accounting) and
// drives request / response exchanges on the simulated device's virtual clock.
#include "link_env.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "base/codec.h"
#include "base/mem.h"
#include "caznic/core.h"
#include "caznic/limits.h"
#include "hal_host.h"
#include "sim_device.h"
#include "unity.h"

enum { kLinesMax = 4096, kPartMax = 8192 };

typedef struct {
  char * lines[kLinesMax];
  size_t count;
  char   part[kPartMax];
  size_t partLen;
} capture_t;

static capture_t m_cap[LINK_COUNT];
static unsigned  m_req = 1000;
static char      m_code[32];
static char      m_msg[200];

static char * dup( const char * t_s ) {

  size_t n   = strlen( t_s ) + 1;
  char * out = malloc( n );
  memcpy( out, t_s, n );
  return out;
}

static const char * str( const cJSON * t_obj, const char * t_key ) {

  const char * s = cJSON_GetStringValue( cJSON_GetObjectItemCaseSensitive( t_obj, t_key ) );
  return s ? s : "";
}

static void addLine( capture_t * t_c ) {

  if ( t_c->count == kLinesMax ) {

    free( t_c->lines[0] );
    memmove( t_c->lines, t_c->lines + 1, ( kLinesMax - 1 ) * sizeof t_c->lines[0] );
    t_c->count--;
  }
  t_c->part[t_c->partLen]  = 0;
  t_c->lines[t_c->count++] = dup( t_c->part );
  t_c->partLen             = 0;
}

static void onTx( hal_link_t t_link, const uint8_t * t_buf, size_t t_n ) {

  capture_t * c = &m_cap[t_link];
  for ( size_t k = 0; k < t_n; ++k ) {

    if ( '\n' == t_buf[k] ) {

      addLine( c );
    }
    else if ( c->partLen + 1 < kPartMax ) {

      c->part[c->partLen++] = (char)t_buf[k];
    }
  }
}

void linkEnvClear( hal_link_t t_link ) {

  capture_t * c = &m_cap[t_link];
  for ( size_t k = 0; k < c->count; ++k ) {

    free( c->lines[k] );
  }
  c->count   = 0;
  c->partLen = 0;
}

void linkEnvOpen( hal_link_t t_link ) {

  linkEnvClear( t_link );
  halHostSetLink( t_link, onTx, true );
}

void linkEnvClose( hal_link_t t_link ) { halHostSetLink( t_link, onTx, false ); }

void linkEnvResetAll( void ) {

  for ( int l = 0; l < LINK_COUNT; ++l ) {

    halHostSetLink( (hal_link_t)l, NULL, false );
    linkEnvClear( (hal_link_t)l );
  }
}

void linkEnvSendRaw( hal_link_t t_link, const char * t_bytes, size_t t_n ) { linkRxBytes( t_link, (const uint8_t *)t_bytes, t_n ); }

// The request as one line with "req" (the given one is kept and returned in *t_req).
static char * withReq( const char * t_json, unsigned * t_req ) {

  char * text = dup( t_json );
  for ( char * p = text; *p; ++p ) {

    *p = '\'' == *p ? '"' : *p;
  }
  cJSON * doc = cJSON_Parse( text );
  free( text );
  TEST_ASSERT_NOT_NULL_MESSAGE( doc, "request is not JSON" );
  const cJSON * req = cJSON_GetObjectItemCaseSensitive( doc, "req" );
  if ( cJSON_IsNumber( req ) ) {

    *t_req = (unsigned)req->valuedouble;
  }
  else {

    cJSON_AddNumberToObject( doc, "req", *t_req );
  }
  char * out = cJSON_PrintUnformatted( doc );
  cJSON_Delete( doc );
  return out;
}

static cJSON * responseFor( hal_link_t t_link, size_t t_from, unsigned t_req ) {

  for ( size_t k = t_from; k < m_cap[t_link].count; ++k ) {

    cJSON * doc = cJSON_Parse( m_cap[t_link].lines[k] );
    const cJSON * req = cJSON_GetObjectItemCaseSensitive( doc, "req" );
    if ( cJSON_IsNumber( req ) && (unsigned)req->valuedouble == t_req ) {

      return doc;
    }
    cJSON_Delete( doc );
  }
  return NULL;
}

cJSON * linkEnvRequestFor( hal_link_t t_link, const char * t_json, uint32_t t_maxMs ) {

  unsigned req  = ++m_req;
  char *   line = withReq( t_json, &req );
  size_t   from = m_cap[t_link].count;
  linkRxBytes( t_link, (const uint8_t *)line, strlen( line ) );
  linkRxBytes( t_link, (const uint8_t *)"\n", 1 );
  cJSON_free( line );
  for ( uint32_t t = 0; t < ( t_maxMs ? t_maxMs : 2000 ); t += 5 ) {

    simDeviceRun( 5 );
    cJSON * res = responseFor( t_link, from, req );
    if ( res ) {

      return res;
    }
  }
  return NULL;
}

cJSON * linkEnvRequest( hal_link_t t_link, const char * t_json ) { return linkEnvRequestFor( t_link, t_json, 0 ); }

static void keepError( const cJSON * t_res ) {

  const cJSON * err = cJSON_GetObjectItemCaseSensitive( t_res, "err" );
  snprintf( m_code, sizeof m_code, "%s", str( err, "code" ) );
  snprintf( m_msg, sizeof m_msg, "%s", str( err, "msg" ) );
}

cJSON * linkEnvOk( hal_link_t t_link, const char * t_json ) {

  char    what[400];
  cJSON * res = linkEnvRequest( t_link, t_json );
  snprintf( what, sizeof what, "no response to %.300s", t_json );
  TEST_ASSERT_NOT_NULL_MESSAGE( res, what );
  if ( !cJSON_IsTrue( cJSON_GetObjectItemCaseSensitive( res, "ok" ) ) ) {

    keepError( res );
    snprintf( what, sizeof what, "%.120s failed: %s: %s", t_json, m_code, m_msg );
    cJSON_Delete( res );
    TEST_FAIL_MESSAGE( what );
  }
  cJSON * r = cJSON_DetachItemFromObjectCaseSensitive( res, "r" );
  cJSON_Delete( res );
  return r ? r : cJSON_CreateObject();
}

const char * linkEnvErr( hal_link_t t_link, const char * t_json ) {

  char    what[400];
  cJSON * res = linkEnvRequest( t_link, t_json );
  snprintf( what, sizeof what, "no response to %.300s", t_json );
  TEST_ASSERT_NOT_NULL_MESSAGE( res, what );
  snprintf( what, sizeof what, "%.300s succeeded", t_json );
  TEST_ASSERT_FALSE_MESSAGE( cJSON_IsTrue( cJSON_GetObjectItemCaseSensitive( res, "ok" ) ), what );
  keepError( res );
  cJSON_Delete( res );
  return m_code;
}

const char * linkEnvLastMsg( void ) { return m_msg; }

size_t linkEnvLineCount( hal_link_t t_link ) { return m_cap[t_link].count; }

const char * linkEnvLine( hal_link_t t_link, size_t t_index ) { return t_index < m_cap[t_link].count ? m_cap[t_link].lines[t_index] : NULL; }

int linkEnvCount( hal_link_t t_link, const char * t_text ) {

  int n = 0;
  for ( size_t k = 0; k < m_cap[t_link].count; ++k ) {

    n += NULL != strstr( m_cap[t_link].lines[k], t_text );
  }
  return n;
}

const char * linkEnvFind( hal_link_t t_link, const char * t_text ) {

  for ( size_t k = m_cap[t_link].count; k > 0; --k ) {

    if ( strstr( m_cap[t_link].lines[k - 1], t_text ) ) {

      return m_cap[t_link].lines[k - 1];
    }
  }
  return NULL;
}

size_t linkEnvLongest( hal_link_t t_link ) {

  size_t n = 0;
  for ( size_t k = 0; k < m_cap[t_link].count; ++k ) {

    size_t len = strlen( m_cap[t_link].lines[k] );
    n          = len > n ? len : n;
  }
  return n;
}

// ---------------------------------------------------------------- transfers

unsigned linkEnvUpload( hal_link_t t_link, const char * t_text, size_t t_len ) {

  char    req[1600], crc[9];
  char    b64[1400];
  codecCrc32Hex( codecCrc32( 0, t_text, t_len ), crc );
  snprintf( req, sizeof req, "{\"cmd\":\"xfer.put\",\"size\":%u,\"crc\":\"%s\"}", (unsigned)t_len, crc );
  cJSON *  r = linkEnvOk( t_link, req );
  unsigned x = (unsigned)cJSON_GetNumberValue( cJSON_GetObjectItemCaseSensitive( r, "x" ) );
  cJSON_Delete( r );
  for ( size_t off = 0; off < t_len; off += kXferChunk ) {

    size_t n = t_len - off < kXferChunk ? t_len - off : kXferChunk;
    codecBase64Encode( (const uint8_t *)t_text + off, n, b64 );
    snprintf( req, sizeof req, "{\"cmd\":\"xfer.data\",\"x\":%u,\"o\":%u,\"d\":\"%s\"}", x, (unsigned)off, b64 );
    cJSON_Delete( linkEnvOk( t_link, req ) );
  }
  return x;
}

char * linkEnvDownload( hal_link_t t_link, const cJSON * t_offer ) {

  unsigned x    = (unsigned)cJSON_GetNumberValue( cJSON_GetObjectItemCaseSensitive( t_offer, "x" ) );
  size_t   size = (size_t)cJSON_GetNumberValue( cJSON_GetObjectItemCaseSensitive( t_offer, "size" ) );
  char *   out  = calloc( 1, size + 1 );
  size_t   off  = 0;
  bool     done = false;
  while ( !done ) {

    char req[96];
    snprintf( req, sizeof req, "{\"cmd\":\"xfer.read\",\"x\":%u,\"o\":%u}", x, (unsigned)off );
    cJSON *      r = linkEnvOk( t_link, req );
    const char * d = cJSON_GetStringValue( cJSON_GetObjectItemCaseSensitive( r, "d" ) );
    size_t       n = 0;
    TEST_ASSERT_TRUE( codecBase64Decode( d, strlen( d ), (uint8_t *)out + off, size - off, &n ) );
    off += n;
    done = cJSON_IsTrue( cJSON_GetObjectItemCaseSensitive( r, "done" ) );
    TEST_ASSERT_EQUAL_UINT32( off, (uint32_t)cJSON_GetNumberValue( cJSON_GetObjectItemCaseSensitive( r, "o" ) ) );
    cJSON_Delete( r );
  }
  TEST_ASSERT_EQUAL_UINT32( size, off );
  return out;
}
