#include "devices.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "dev_display.h"
#include "i2cbus.h"
#include "proto.h"
#include "settings.h"

#define MAX_DEV 16

typedef struct dev_s dev_s;

typedef struct {
  const char * type;
  const char * name;
  const char * group;
  uint8_t      addrs[9];  // first = default, 0-terminated
  bool ( *begin )( dev_s * );
  bool ( *poll )( dev_s *, cJSON * v );
  bool ( *action )( dev_s *, const char * a, const cJSON * args, ctx_t * c );
  bool ( *test )( dev_s *, ctx_t * c );
} drv_t;

struct dev_s {
  char           id[24];
  char           name[32];
  const drv_t *  drv;
  uint8_t        addr;
  int            ch;
  const char *   st;
  bool           begun;
  uint8_t        fails;
  uint32_t       next;
  union {
    disp_t disp;
    struct { uint8_t buf[351]; uint8_t cur; } is31;
    struct { float t, rh; } sht;
    struct { float a; uint8_t ag, gg; } icm;
    struct { char uid[17]; } st25;
    struct { uint8_t out; } pcf;
    struct { float hpa; } lps;
  } u;
};

static dev_s m_dev[MAX_DEV];
static int   m_n  = 0;
static int   m_rr = 0;

static bool fail( ctx_t * t_c, const char * t_a ) { return ctxFail( t_c, "unknown action: %s", t_a ); }

static uint32_t rgbArg( const cJSON * t_args ) { return (uint32_t)strtoul( jStr( t_args, "rgb", "ffffff" ), NULL, 16 ); }

static bool defaultPoll( dev_s * t_d, cJSON * t_v ) {

  (void)t_v;
  return i2cProbe( t_d->addr, t_d->ch );
}

static bool defaultTest( dev_s * t_d, ctx_t * t_c ) {

  cJSON * v  = cJSON_AddObjectToObject( t_c->data, "v" );
  bool    ok = t_d->drv->poll( t_d, v );
  cJSON_AddStringToObject( t_c->data, "msg", ok ? "antwortet" : "keine Antwort" );
  return ok;
}

// ================================================================ displays
static bool dispBeginW( dev_s * t_d, int t_h, bool t_sh ) {

  t_d->u.disp.addr   = t_d->addr;
  t_d->u.disp.ch     = t_d->ch;
  t_d->u.disp.w      = 128;
  t_d->u.disp.h      = (uint8_t)t_h;
  t_d->u.disp.sh1107 = t_sh;
  return dispBegin( &t_d->u.disp );
}

static bool beginSsd64( dev_s * t_d ) { return dispBeginW( t_d, 64, false ); }
static bool beginSsd32( dev_s * t_d ) { return dispBeginW( t_d, 32, false ); }
static bool beginSh1107( dev_s * t_d ) { return dispBeginW( t_d, 128, true ); }

static bool dispAction( dev_s * t_d, const char * t_a, const cJSON * t_args, ctx_t * t_c ) {

  disp_t * d = &t_d->u.disp;
  if ( !strcmp( t_a, "text" ) ) {

    dispClear( d );
    dispText( d, 0, 0, jStr( t_args, "text", "" ) );
    return dispShow( d ) || ctxFail( t_c, "i2c write failed" );
  }
  if ( !strcmp( t_a, "test" ) ) {

    dispTestPattern( d );
    return dispShow( d ) || ctxFail( t_c, "i2c write failed" );
  }
  if ( !strcmp( t_a, "clear" ) ) {

    dispClear( d );
    return dispShow( d ) || ctxFail( t_c, "i2c write failed" );
  }
  if ( !strcmp( t_a, "contrast" ) ) {

    dispContrast( d, (uint8_t)jNum( t_args, "v", 0x8F ) );
    return true;
  }
  if ( !strcmp( t_a, "invert" ) ) {

    dispInvert( d, jBool( t_args, "on", false ) );
    return true;
  }
  return fail( t_c, t_a );
}

static bool dispTest( dev_s * t_d, ctx_t * t_c ) {

  dispTestPattern( &t_d->u.disp );
  bool ok = dispShow( &t_d->u.disp );
  cJSON_AddStringToObject( t_c->data, "msg", ok ? "Testbild gesendet" : "Schreiben fehlgeschlagen" );
  return ok;
}

// ================================================================ IS31FL3741 13x9 RGB matrix (Adafruit 5201)
static bool is31Page( dev_s * t_d, uint8_t t_p ) {

  return i2cReg8( t_d->addr, 0xFE, 0xC5, t_d->ch ) && i2cReg8( t_d->addr, 0xFD, t_p, t_d->ch );
}

static bool is31WriteBlock( dev_s * t_d, uint8_t t_page, const uint8_t * t_b, int t_n ) {

  if ( !is31Page( t_d, t_page ) ) {

    return false;
  }
  uint8_t buf[33];
  for ( int off = 0; off < t_n; off += 32 ) {

    int k  = t_n - off < 32 ? t_n - off : 32;
    buf[0] = (uint8_t)off;
    memcpy( buf + 1, t_b + off, k );
    if ( !i2cWrite( t_d->addr, buf, k + 1, t_d->ch ) ) {

      return false;
    }
  }
  return true;
}

static bool is31Show( dev_s * t_d ) {

  return is31WriteBlock( t_d, 0, t_d->u.is31.buf, 180 ) && is31WriteBlock( t_d, 1, t_d->u.is31.buf + 180, 171 );
}

static void is31Px( dev_s * t_d, int t_x, int t_y, uint32_t t_rgb ) {

  if ( t_x < 0 || t_y < 0 || t_x >= 13 || t_y >= 9 ) {

    return;
  }
  static const uint8_t rowmap[] = { 8, 5, 4, 3, 2, 1, 0, 7, 6 };
  int     y   = rowmap[t_y];
  int     off = ( t_x + ( ( t_x < 10 ) ? ( y * 10 ) : ( 80 + y * 3 ) ) ) * 3;
  uint8_t r = ( t_rgb >> 16 ) & 0xFF, gg = ( t_rgb >> 8 ) & 0xFF, b = t_rgb & 0xFF;
  // board order is BGR: r at +2, g at +1, b at +0; odd columns and the last column are rotated
  int ro = 2, go = 1, bo = 0;
  if ( ( t_x & 1 ) || 12 == t_x ) {

    static const uint8_t remap[] = { 2, 0, 1 };
    ro = remap[ro];
    go = remap[go];
    bo = remap[bo];
  }
  t_d->u.is31.buf[off + ro] = r;
  t_d->u.is31.buf[off + go] = gg;
  t_d->u.is31.buf[off + bo] = b;
}

static void is31PxCb( void * t_ctx, int t_x, int t_y ) { is31Px( (dev_s*)t_ctx, t_x, t_y, 0x0080FF ); }

static bool beginIs31( dev_s * t_d ) {

  uint8_t scale[180];
  memset( scale, 0xFF, sizeof scale );
  if ( !is31Page( t_d, 4 ) || !i2cReg8( t_d->addr, 0x3F, 0xAE, t_d->ch ) ) {  // reset

    return false;
  }
  t_d->u.is31.cur = 8;
  memset( t_d->u.is31.buf, 0, sizeof t_d->u.is31.buf );
  return is31WriteBlock( t_d, 2, scale, 180 ) && is31WriteBlock( t_d, 3, scale, 171 ) && is31Show( t_d ) &&
         is31Page( t_d, 4 ) && i2cReg8( t_d->addr, 0x01, t_d->u.is31.cur, t_d->ch ) &&
         i2cReg8( t_d->addr, 0x00, 0x01, t_d->ch );  // normal operation
}

static uint32_t hue( int t_h ) {

  t_h %= 1536;
  uint8_t x = t_h & 0xFF;
  switch ( t_h >> 8 ) {

  case 0:  return 0xFF0000 | ( x << 8 );
  case 1:  return ( ( 255u - x ) << 16 ) | 0x00FF00;
  case 2:  return 0x00FF00 | x;
  case 3:  return ( ( 255u - x ) << 8 ) | 0x0000FF;
  case 4:  return ( (uint32_t)x << 16 ) | 0x0000FF;
  default: return 0xFF0000 | ( 255u - x );
  }
}

static bool is31Action( dev_s * t_d, const char * t_a, const cJSON * t_args, ctx_t * t_c ) {

  if ( !strcmp( t_a, "test" ) ) {

    for ( int x = 0; x < 13; ++x ) {

      for ( int y = 0; y < 9; ++y ) {

        uint32_t c = hue( ( x * 9 + y ) * 13 );
        is31Px( t_d, x, y, ( ( ( c >> 16 ) & 0xFF ) / 4 << 16 ) | ( ( ( c >> 8 ) & 0xFF ) / 4 << 8 ) | ( c & 0xFF ) / 4 );
      }
    }
  }
  else if ( !strcmp( t_a, "fill" ) ) {

    uint32_t c = rgbArg( t_args );
    for ( int x = 0; x < 13; ++x ) {

      for ( int y = 0; y < 9; ++y ) {

        is31Px( t_d, x, y, c );
      }
    }
  }
  else if ( !strcmp( t_a, "clear" ) ) {

    memset( t_d->u.is31.buf, 0, sizeof t_d->u.is31.buf );
  }
  else if ( !strcmp( t_a, "text" ) ) {

    memset( t_d->u.is31.buf, 0, sizeof t_d->u.is31.buf );
    const char * s = jStr( t_args, "text", "" );
    for ( int k = 0; s[k] && k < 2; ++k ) {

      fontDraw( s[k], is31PxCb, t_d, k * 6 + 1, 1 );
    }
  }
  else if ( !strcmp( t_a, "current" ) ) {

    t_d->u.is31.cur = (uint8_t)jNum( t_args, "v", 8 );
    if ( t_d->u.is31.cur > 40 ) {

      ctxWarn( t_c, "3V3_EXT is limited to ~0.3 A for all Qwiic devices" );
    }
    return ( is31Page( t_d, 4 ) && i2cReg8( t_d->addr, 0x01, t_d->u.is31.cur, t_d->ch ) ) || ctxFail( t_c, "i2c write failed" );
  }
  else {

    return fail( t_c, t_a );
  }
  return is31Show( t_d ) || ctxFail( t_c, "i2c write failed" );
}

static bool is31Test( dev_s * t_d, ctx_t * t_c ) {

  bool ok = is31Action( t_d, "test", NULL, t_c );
  cJSON_AddStringToObject( t_c->data, "msg", ok ? "Testmuster" : "Schreiben fehlgeschlagen" );
  return ok;
}

// ================================================================ seesaw (NeoSlider, Rotary Encoder)
static bool ssWrite( dev_s * t_d, uint8_t t_base, uint8_t t_fn, const uint8_t * t_b, size_t t_n ) {

  uint8_t buf[40];
  buf[0] = t_base;
  buf[1] = t_fn;
  memcpy( buf + 2, t_b, t_n );
  return i2cWrite( t_d->addr, buf, t_n + 2, t_d->ch );
}

static bool ssRead( dev_s * t_d, uint8_t t_base, uint8_t t_fn, uint8_t * t_r, size_t t_n, uint32_t t_us ) {

  uint8_t a[2] = { t_base, t_fn };
  if ( !i2cWrite( t_d->addr, a, 2, t_d->ch ) ) {

    return false;
  }
  delayMs( t_us / 1000 + 1 );
  return i2cRead( t_d->addr, t_r, t_n, t_d->ch );
}

static bool ssBegin( dev_s * t_d, uint8_t t_pixPin, uint16_t t_pixCount ) {

  uint8_t rst = 0xFF;
  ssWrite( t_d, 0x00, 0x7F, &rst, 1 );  // SW reset
  delayMs( 20 );
  uint8_t id = 0;
  if ( !ssRead( t_d, 0x00, 0x01, &id, 1, 500 ) || !( 0x55 == id || ( id >= 0x84 && id <= 0x88 ) ) ) {

    return false;
  }
  uint8_t pin = t_pixPin, spd = 1, len[2] = { (uint8_t)( t_pixCount * 3 >> 8 ), (uint8_t)( t_pixCount * 3 ) };
  return ssWrite( t_d, 0x0E, 0x01, &pin, 1 ) && ssWrite( t_d, 0x0E, 0x02, &spd, 1 ) && ssWrite( t_d, 0x0E, 0x03, len, 2 );
}

static bool ssPixels( dev_s * t_d, int t_n, uint32_t t_rgb ) {

  uint8_t buf[2 + 4 * 3];
  buf[0] = 0;
  buf[1] = 0;
  for ( int k = 0; k < t_n; ++k ) {

    buf[2 + k * 3]     = ( t_rgb >> 8 ) & 0xFF;   // G
    buf[2 + k * 3 + 1] = ( t_rgb >> 16 ) & 0xFF;  // R
    buf[2 + k * 3 + 2] = t_rgb & 0xFF;            // B
  }
  return ssWrite( t_d, 0x0E, 0x04, buf, 2 + t_n * 3 ) && ssWrite( t_d, 0x0E, 0x05, NULL, 0 );
}

static bool beginSlider( dev_s * t_d ) { return ssBegin( t_d, 14, 4 ) && ssPixels( t_d, 4, 0 ); }

static bool pollSlider( dev_s * t_d, cJSON * t_v ) {

  uint8_t b[2];
  if ( !ssRead( t_d, 0x09, 0x07 + 18, b, 2, 1000 ) ) {

    return false;
  }
  cJSON_AddNumberToObject( t_v, "pos", ( b[0] << 8 ) | b[1] );
  return true;
}

static bool sliderAction( dev_s * t_d, const char * t_a, const cJSON * t_args, ctx_t * t_c ) {

  if ( strcmp( t_a, "rgb" ) ) {

    return fail( t_c, t_a );
  }
  return ssPixels( t_d, 4, rgbArg( t_args ) ) || ctxFail( t_c, "i2c write failed" );
}

static bool beginEncoder( dev_s * t_d ) {

  if ( !ssBegin( t_d, 6, 1 ) ) {

    return false;
  }
  uint8_t mask[4] = { 0x01, 0x00, 0x00, 0x00 };  // pin 24
  return ssWrite( t_d, 0x01, 0x03, mask, 4 ) && ssWrite( t_d, 0x01, 0x0B, mask, 4 ) && ssWrite( t_d, 0x01, 0x05, mask, 4 ) &&
         ssPixels( t_d, 1, 0 );
}

static bool pollEncoder( dev_s * t_d, cJSON * t_v ) {

  uint8_t p[4], gp[4];
  if ( !ssRead( t_d, 0x11, 0x30, p, 4, 500 ) || !ssRead( t_d, 0x01, 0x04, gp, 4, 500 ) ) {

    return false;
  }
  int32_t pos = (int32_t)( ( (uint32_t)p[0] << 24 ) | ( (uint32_t)p[1] << 16 ) | ( p[2] << 8 ) | p[3] );
  cJSON_AddNumberToObject( t_v, "pos", -pos );
  cJSON_AddBoolToObject( t_v, "btn", !( gp[0] & 0x01 ) );
  return true;
}

static bool encoderAction( dev_s * t_d, const char * t_a, const cJSON * t_args, ctx_t * t_c ) {

  if ( !strcmp( t_a, "rgb" ) ) {

    return ssPixels( t_d, 1, rgbArg( t_args ) ) || ctxFail( t_c, "i2c write failed" );
  }
  if ( !strcmp( t_a, "zero" ) ) {

    uint8_t z[4] = { 0 };
    return ssWrite( t_d, 0x11, 0x30, z, 4 ) || ctxFail( t_c, "i2c write failed" );
  }
  return fail( t_c, t_a );
}

// ================================================================ MPR121
static bool beginMpr( dev_s * t_d ) {

  uint8_t a = t_d->addr;
  int     c = t_d->ch;
  if ( !i2cReg8( a, 0x80, 0x63, c ) ) {

    return false;
  }
  delayMs( 2 );
  uint8_t cfg2 = 0;
  if ( !i2cReadReg( a, 0x5D, &cfg2, 1, c ) || 0x24 != cfg2 ) {

    return false;
  }
  i2cReg8( a, 0x5E, 0x00, c );
  for ( int k = 0; k < 12; ++k ) {

    i2cReg8( a, (uint8_t)( 0x41 + 2 * k ), 12, c );
    i2cReg8( a, (uint8_t)( 0x42 + 2 * k ), 6, c );
  }
  static const uint8_t regs[][2] = { { 0x2B, 1 }, { 0x2C, 1 }, { 0x2D, 0x0E }, { 0x2E, 0 }, { 0x2F, 1 }, { 0x30, 5 },
                                     { 0x31, 1 }, { 0x32, 0 }, { 0x33, 0 },    { 0x34, 0 }, { 0x35, 0 }, { 0x5B, 0 },
                                     { 0x5C, 0x10 }, { 0x5D, 0x20 }, { 0x5E, 0x8C } };
  for ( size_t k = 0; k < sizeof regs / 2; ++k ) {

    if ( !i2cReg8( a, regs[k][0], regs[k][1], c ) ) {

      return false;
    }
  }
  return true;
}

static bool pollMpr( dev_s * t_d, cJSON * t_v ) {

  uint8_t t[2], f[24];
  if ( !i2cReadReg( t_d->addr, 0x00, t, 2, t_d->ch ) || !i2cReadReg( t_d->addr, 0x04, f, 24, t_d->ch ) ) {

    return false;
  }
  cJSON_AddNumberToObject( t_v, "touch", ( t[0] | ( t[1] << 8 ) ) & 0x0FFF );
  cJSON * arr = cJSON_AddArrayToObject( t_v, "filt" );
  for ( int k = 0; k < 12; ++k ) {

    cJSON_AddItemToArray( arr, cJSON_CreateNumber( ( f[2 * k] | ( f[2 * k + 1] << 8 ) ) & 0x3FF ) );
  }
  return true;
}

// ================================================================ SHT40
static bool shtCmd( dev_s * t_d, uint8_t t_cmd, uint32_t t_waitMs, uint8_t * t_r ) {

  if ( !i2cWrite( t_d->addr, &t_cmd, 1, t_d->ch ) ) {

    return false;
  }
  delayMs( t_waitMs );
  return i2cRead( t_d->addr, t_r, 6, t_d->ch );
}

static bool beginSht( dev_s * t_d ) {

  uint8_t r[6];
  return shtCmd( t_d, 0x89, 2, r );
}

static bool pollSht( dev_s * t_d, cJSON * t_v ) {

  uint8_t r[6];
  if ( !shtCmd( t_d, 0xF6, 6, r ) ) {  // medium precision

    return false;
  }
  t_d->u.sht.t  = -45 + 175.0f * ( ( r[0] << 8 ) | r[1] ) / 65535.0f;
  t_d->u.sht.rh = -6 + 125.0f * ( ( r[3] << 8 ) | r[4] ) / 65535.0f;
  if ( t_d->u.sht.rh < 0 ) t_d->u.sht.rh = 0;
  if ( t_d->u.sht.rh > 100 ) t_d->u.sht.rh = 100;
  jAddNum( t_v, "t", t_d->u.sht.t, 2 );
  jAddNum( t_v, "rh", t_d->u.sht.rh, 1 );
  return true;
}

static bool shtAction( dev_s * t_d, const char * t_a, const cJSON * t_args, ctx_t * t_c ) {

  (void)t_args;
  if ( strcmp( t_a, "heat" ) ) {

    return fail( t_c, t_a );
  }
  uint8_t r[6];
  if ( !shtCmd( t_d, 0x39, 1100, r ) ) {  // 200 mW, 1 s

    return ctxFail( t_c, "i2c failed" );
  }
  jAddNum( t_c->data, "t_after", -45 + 175.0f * ( ( r[0] << 8 ) | r[1] ) / 65535.0f, 2 );
  return true;
}

static bool shtTest( dev_s * t_d, ctx_t * t_c ) {

  cJSON * v  = cJSON_AddObjectToObject( t_c->data, "v" );
  bool    ok = pollSht( t_d, v ) && t_d->u.sht.t > -10 && t_d->u.sht.t < 60;
  uint8_t r[6];
  if ( shtCmd( t_d, 0x89, 2, r ) ) {

    cJSON_AddNumberToObject( t_c->data, "serial", (double)( ( (uint32_t)r[0] << 24 ) | ( (uint32_t)r[1] << 16 ) | ( r[3] << 8 ) | r[4] ) );
  }
  cJSON_AddStringToObject( t_c->data, "msg", ok ? "Werte plausibel" : "Werte unplausibel" );
  return ok;
}

// ================================================================ VEML7700
static bool beginVeml( dev_s * t_d ) {

  uint8_t cfg[3] = { 0x00, 0x00, 0x00 };  // gain x1, 100 ms, power on
  return i2cWrite( t_d->addr, cfg, 3, t_d->ch );
}

static bool pollVeml( dev_s * t_d, cJSON * t_v ) {

  uint8_t a[2], w[2];
  if ( !i2cReadReg( t_d->addr, 0x04, a, 2, t_d->ch ) || !i2cReadReg( t_d->addr, 0x05, w, 2, t_d->ch ) ) {

    return false;
  }
  int als = a[0] | ( a[1] << 8 );
  jAddNum( t_v, "lux", als * 0.0576, 1 );
  cJSON_AddNumberToObject( t_v, "als", als );
  cJSON_AddNumberToObject( t_v, "white", w[0] | ( w[1] << 8 ) );
  return true;
}

// ================================================================ VL6180X (16-bit registers)
static bool vlW( dev_s * t_d, uint16_t t_r, uint8_t t_v ) {

  uint8_t b[3] = { (uint8_t)( t_r >> 8 ), (uint8_t)t_r, t_v };
  return i2cWrite( t_d->addr, b, 3, t_d->ch );
}

static bool vlR( dev_s * t_d, uint16_t t_r, uint8_t * t_v ) {

  uint8_t a[2] = { (uint8_t)( t_r >> 8 ), (uint8_t)t_r };
  return i2cWriteRead( t_d->addr, a, 2, t_v, 1, t_d->ch );
}

static bool beginVl( dev_s * t_d ) {

  uint8_t id = 0, fresh = 0;
  if ( !vlR( t_d, 0x000, &id ) || 0xB4 != id ) {

    return false;
  }
  vlR( t_d, 0x016, &fresh );
  if ( fresh & 0x01 ) {

    static const uint16_t init[][2] = {
      { 0x0207, 0x01 }, { 0x0208, 0x01 }, { 0x0096, 0x00 }, { 0x0097, 0xfd }, { 0x00e3, 0x00 }, { 0x00e4, 0x04 },
      { 0x00e5, 0x02 }, { 0x00e6, 0x01 }, { 0x00e7, 0x03 }, { 0x00f5, 0x02 }, { 0x00d9, 0x05 }, { 0x00db, 0xce },
      { 0x00dc, 0x03 }, { 0x00dd, 0xf8 }, { 0x009f, 0x00 }, { 0x00a3, 0x3c }, { 0x00b7, 0x00 }, { 0x00bb, 0x3c },
      { 0x00b2, 0x09 }, { 0x00ca, 0x09 }, { 0x0198, 0x01 }, { 0x01b0, 0x17 }, { 0x01ad, 0x00 }, { 0x00ff, 0x05 },
      { 0x0100, 0x05 }, { 0x0199, 0x05 }, { 0x01a6, 0x1b }, { 0x01ac, 0x3e }, { 0x01a7, 0x1f }, { 0x0030, 0x00 },
      { 0x0011, 0x10 }, { 0x010a, 0x30 }, { 0x003f, 0x46 }, { 0x0031, 0xFF }, { 0x0041, 0x63 }, { 0x002e, 0x01 },
      { 0x001b, 0x09 }, { 0x003e, 0x31 }, { 0x0014, 0x24 } };
    for ( size_t k = 0; k < sizeof init / sizeof init[0]; ++k ) {

      if ( !vlW( t_d, init[k][0], (uint8_t)init[k][1] ) ) {

        return false;
      }
    }
    vlW( t_d, 0x016, 0x00 );
  }
  return true;
}

static bool pollVl( dev_s * t_d, cJSON * t_v ) {

  uint8_t s = 0, mm = 0;
  uint32_t t0 = nowMs();
  do {

    if ( !vlR( t_d, 0x04D, &s ) ) {

      return false;
    }
  } while ( !( s & 0x01 ) && nowMs() - t0 < 30 );
  vlW( t_d, 0x018, 0x01 );
  t0 = nowMs();
  do {

    if ( !vlR( t_d, 0x04F, &s ) ) {

      return false;
    }
  } while ( !( s & 0x04 ) && nowMs() - t0 < 50 );
  vlR( t_d, 0x062, &mm );
  vlR( t_d, 0x04D, &s );
  vlW( t_d, 0x015, 0x07 );
  int st = s >> 4;
  cJSON_AddNumberToObject( t_v, "st", st );
  if ( 0 == st ) {

    cJSON_AddNumberToObject( t_v, "mm", mm );
  }
  else {

    cJSON_AddNullToObject( t_v, "mm" );
  }
  return true;
}

// ================================================================ ICM-20948 (+ AK09916 via bypass at 0x0C)
static bool icmBank( dev_s * t_d, uint8_t t_b ) { return i2cReg8( t_d->addr, 0x7F, (uint8_t)( t_b << 4 ), t_d->ch ); }

static void icmRanges( dev_s * t_d ) {

  static const uint8_t gs[] = { 2, 4, 8, 16 };
  static const uint16_t ds[] = { 250, 500, 1000, 2000 };
  (void)gs;
  (void)ds;
  icmBank( t_d, 2 );
  i2cReg8( t_d->addr, 0x01, (uint8_t)( ( t_d->u.icm.gg << 1 ) | 0x01 ), t_d->ch );  // GYRO_CONFIG_1, DLPF on
  i2cReg8( t_d->addr, 0x14, (uint8_t)( ( t_d->u.icm.ag << 1 ) | 0x01 ), t_d->ch );  // ACCEL_CONFIG, DLPF on
  icmBank( t_d, 0 );
}

static bool beginIcm( dev_s * t_d ) {

  uint8_t who = 0;
  if ( !icmBank( t_d, 0 ) || !i2cReadReg( t_d->addr, 0x00, &who, 1, t_d->ch ) || 0xEA != who ) {

    return false;
  }
  i2cReg8( t_d->addr, 0x06, 0x80, t_d->ch );  // reset
  delayMs( 50 );
  icmBank( t_d, 0 );
  i2cReg8( t_d->addr, 0x06, 0x01, t_d->ch );  // wake, auto clock
  i2cReg8( t_d->addr, 0x07, 0x00, t_d->ch );  // accel + gyro on
  i2cReg8( t_d->addr, 0x03, 0x00, t_d->ch );  // I2C master off
  i2cReg8( t_d->addr, 0x0F, 0x02, t_d->ch );  // bypass: AK09916 appears at 0x0C
  t_d->u.icm.ag = 0;
  t_d->u.icm.gg = 0;
  icmRanges( t_d );
  delayMs( 10 );
  i2cReg8( 0x0C, 0x31, 0x08, t_d->ch );  // AK09916 continuous 100 Hz
  return true;
}

static bool pollIcm( dev_s * t_d, cJSON * t_v ) {

  uint8_t b[14];
  if ( !i2cReadReg( t_d->addr, 0x2D, b, 14, t_d->ch ) ) {

    return false;
  }
  static const float aS[] = { 16384, 8192, 4096, 2048 };
  static const float gS[] = { 131, 65.5f, 32.8f, 16.4f };
  float ax = (int16_t)( ( b[0] << 8 ) | b[1] ) / aS[t_d->u.icm.ag];
  float ay = (int16_t)( ( b[2] << 8 ) | b[3] ) / aS[t_d->u.icm.ag];
  float az = (int16_t)( ( b[4] << 8 ) | b[5] ) / aS[t_d->u.icm.ag];
  jAddNum( t_v, "ax", ax, 3 );
  jAddNum( t_v, "ay", ay, 3 );
  jAddNum( t_v, "az", az, 3 );
  jAddNum( t_v, "gx", (int16_t)( ( b[6] << 8 ) | b[7] ) / gS[t_d->u.icm.gg], 2 );
  jAddNum( t_v, "gy", (int16_t)( ( b[8] << 8 ) | b[9] ) / gS[t_d->u.icm.gg], 2 );
  jAddNum( t_v, "gz", (int16_t)( ( b[10] << 8 ) | b[11] ) / gS[t_d->u.icm.gg], 2 );
  jAddNum( t_v, "t", (int16_t)( ( b[12] << 8 ) | b[13] ) / 333.87f + 21.0f, 1 );
  t_d->u.icm.a = sqrtf( ax * ax + ay * ay + az * az );
  uint8_t m[9];
  if ( i2cReadReg( 0x0C, 0x10, m, 9, t_d->ch ) && ( m[0] & 0x01 ) ) {  // ST1 .. ST2 (reading ST2 releases data)

    jAddNum( t_v, "mx", (int16_t)( m[1] | ( m[2] << 8 ) ) * 0.15f, 1 );
    jAddNum( t_v, "my", (int16_t)( m[3] | ( m[4] << 8 ) ) * 0.15f, 1 );
    jAddNum( t_v, "mz", (int16_t)( m[5] | ( m[6] << 8 ) ) * 0.15f, 1 );
  }
  return true;
}

static bool icmAction( dev_s * t_d, const char * t_a, const cJSON * t_args, ctx_t * t_c ) {

  if ( strcmp( t_a, "range" ) ) {

    return fail( t_c, t_a );
  }
  int gr = (int)jNum( t_args, "g", 0 ), dps = (int)jNum( t_args, "dps", 0 );
  if ( gr ) t_d->u.icm.ag = 2 == gr ? 0 : 4 == gr ? 1 : 8 == gr ? 2 : 3;
  if ( dps ) t_d->u.icm.gg = 250 == dps ? 0 : 500 == dps ? 1 : 1000 == dps ? 2 : 3;
  icmRanges( t_d );
  return true;
}

static bool icmTest( dev_s * t_d, ctx_t * t_c ) {

  cJSON * v  = cJSON_AddObjectToObject( t_c->data, "v" );
  bool    ok = pollIcm( t_d, v ) && t_d->u.icm.a > 0.85f && t_d->u.icm.a < 1.15f;
  jAddNum( t_c->data, "g", t_d->u.icm.a, 3 );
  cJSON_AddStringToObject( t_c->data, "msg", ok ? "|a| = 1 g" : "|a| nicht 1 g (ruhig liegen lassen)" );
  return ok;
}

// ================================================================ LPS33HW
static bool beginLps( dev_s * t_d ) {

  uint8_t who = 0;
  if ( !i2cReadReg( t_d->addr, 0x0F, &who, 1, t_d->ch ) || 0xB1 != who ) {

    return false;
  }
  return i2cReg8( t_d->addr, 0x10, 0x22, t_d->ch );  // 10 Hz, BDU
}

static bool pollLps( dev_s * t_d, cJSON * t_v ) {

  uint8_t b[5];
  if ( !i2cReadReg( t_d->addr, 0x28, b, 5, t_d->ch ) ) {

    return false;
  }
  int32_t p = (int32_t)( ( (uint32_t)b[2] << 24 ) | ( (uint32_t)b[1] << 16 ) | ( (uint32_t)b[0] << 8 ) ) >> 8;
  t_d->u.lps.hpa = p / 4096.0f;
  jAddNum( t_v, "hpa", t_d->u.lps.hpa, 2 );
  jAddNum( t_v, "t", (int16_t)( b[3] | ( b[4] << 8 ) ) / 100.0f, 2 );
  return true;
}

static bool lpsTest( dev_s * t_d, ctx_t * t_c ) {

  cJSON * v  = cJSON_AddObjectToObject( t_c->data, "v" );
  bool    ok = pollLps( t_d, v ) && t_d->u.lps.hpa > 800 && t_d->u.lps.hpa < 1100;
  cJSON_AddStringToObject( t_c->data, "msg", ok ? "Druck plausibel" : "Druck unplausibel" );
  return ok;
}

// ================================================================ PCF8574
static bool beginPcf( dev_s * t_d ) {

  t_d->u.pcf.out = 0xFF;
  return i2cWrite( t_d->addr, &t_d->u.pcf.out, 1, t_d->ch );
}

static bool pollPcf( dev_s * t_d, cJSON * t_v ) {

  uint8_t in;
  if ( !i2cRead( t_d->addr, &in, 1, t_d->ch ) ) {

    return false;
  }
  cJSON_AddNumberToObject( t_v, "in", in );
  cJSON_AddNumberToObject( t_v, "out", t_d->u.pcf.out );
  return true;
}

static bool pcfAction( dev_s * t_d, const char * t_a, const cJSON * t_args, ctx_t * t_c ) {

  if ( strcmp( t_a, "write" ) ) {

    return fail( t_c, t_a );
  }
  t_d->u.pcf.out = (uint8_t)jNum( t_args, "v", 0xFF );
  return i2cWrite( t_d->addr, &t_d->u.pcf.out, 1, t_d->ch ) || ctxFail( t_c, "i2c write failed" );
}

// ================================================================ ST25DV16K: user memory 0x53, system area 0x57
static bool stRd( dev_s * t_d, uint8_t t_dev, uint16_t t_reg, uint8_t * t_b, size_t t_n ) {

  uint8_t a[2] = { (uint8_t)( t_reg >> 8 ), (uint8_t)t_reg };
  return i2cWriteRead( t_dev, a, 2, t_b, t_n, t_d->ch );
}

static bool stWr( dev_s * t_d, uint16_t t_reg, const uint8_t * t_b, size_t t_n ) {

  uint8_t buf[2 + 16];
  buf[0] = t_reg >> 8;
  buf[1] = (uint8_t)t_reg;
  memcpy( buf + 2, t_b, t_n );
  if ( !i2cWrite( t_d->addr, buf, 2 + t_n, t_d->ch ) ) {

    return false;
  }
  uint32_t t0 = nowMs();
  while ( nowMs() - t0 < 100 ) {  // ACK polling while programming

    if ( i2cProbe( t_d->addr, t_d->ch ) ) {

      return true;
    }
    delayMs( 2 );
  }
  return false;
}

static bool beginSt( dev_s * t_d ) {

  uint8_t u[8];
  if ( !stRd( t_d, 0x57, 0x0018, u, 8 ) ) {

    return false;
  }
  for ( int k = 0; k < 8; ++k ) {

    sprintf( t_d->u.st25.uid + 2 * k, "%02X", u[7 - k] );
  }
  return true;
}

static bool pollSt( dev_s * t_d, cJSON * t_v ) {

  if ( !i2cProbe( t_d->addr, t_d->ch ) ) {

    return false;
  }
  cJSON_AddStringToObject( t_v, "uid", t_d->u.st25.uid );
  return true;
}

static bool stMemtest( dev_s * t_d, ctx_t * t_c ) {

  const uint16_t at = 0x07F0;
  uint8_t        orig[16], pat[16], back[16];
  if ( !stRd( t_d, t_d->addr, at, orig, 16 ) ) {

    return ctxFail( t_c, "read failed" );
  }
  for ( int k = 0; k < 16; ++k ) {

    pat[k] = (uint8_t)( 0xA5 ^ ( k * 17 ) ^ ( nowMs() & 0xFF ) );
  }
  bool ok = true;
  for ( int k = 0; k < 16 && ok; k += 4 ) {

    ok = stWr( t_d, at + k, pat + k, 4 );
  }
  ok = ok && stRd( t_d, t_d->addr, at, back, 16 ) && 0 == memcmp( pat, back, 16 );
  for ( int k = 0; k < 16; k += 4 ) {

    stWr( t_d, at + k, orig + k, 4 );
  }
  cJSON_AddBoolToObject( t_c->data, "pass", ok );
  cJSON_AddStringToObject( t_c->data, "msg", ok ? "16 Byte geschrieben und gelesen" : "Speichertest fehlgeschlagen" );
  return ok;
}

static bool stAction( dev_s * t_d, const char * t_a, const cJSON * t_args, ctx_t * t_c ) {

  (void)t_args;
  if ( !strcmp( t_a, "memtest" ) ) {

    stMemtest( t_d, t_c );
    return true;
  }
  return fail( t_c, t_a );
}

static bool stTest( dev_s * t_d, ctx_t * t_c ) {

  cJSON_AddStringToObject( t_c->data, "uid", t_d->u.st25.uid );
  bool ok = stMemtest( t_d, t_c );
  cJSON_DeleteItemFromObject( t_c->data, "pass" );
  return ok;
}

// ================================================================ PCA9546 mux
static bool beginMux( dev_s * t_d ) {

  i2cSetMux( t_d->addr );
  return i2cProbe( t_d->addr, -1 );
}

static bool pollMux( dev_s * t_d, cJSON * t_v ) {

  uint8_t c;
  if ( !i2cRead( t_d->addr, &c, 1, -1 ) ) {

    return false;
  }
  cJSON_AddNumberToObject( t_v, "ch", c & 1 ? 0 : c & 2 ? 1 : c & 4 ? 2 : c & 8 ? 3 : -1 );
  cJSON_AddNumberToObject( t_v, "reg", c );
  return true;
}

static bool muxTest( dev_s * t_d, ctx_t * t_c ) {

  bool ok = true;
  for ( int k = 0; k < 4 && ok; ++k ) {

    uint8_t bit = (uint8_t)( 1 << k ), c = 0;
    ok = i2cWrite( t_d->addr, &bit, 1, -1 ) && i2cRead( t_d->addr, &c, 1, -1 ) && c == bit;
  }
  i2cSetMux( t_d->addr );  // forget cached channel
  cJSON_AddStringToObject( t_c->data, "msg", ok ? "alle 4 Kanäle schaltbar" : "Kanalwahl fehlgeschlagen" );
  return ok;
}

// ================================================================ type table
static const drv_t kDrv[] = {
  { "ssd1306_64", "OLED 1.3\" 128x64", "Displays", { 0x3D, 0x3C }, beginSsd64, defaultPoll, dispAction, dispTest },
  { "ssd1306_32", "OLED 0.91\" 128x32", "Displays", { 0x3C }, beginSsd32, defaultPoll, dispAction, dispTest },
  { "sh1107", "OLED 1.12\" 128x128", "Displays", { 0x3D, 0x3C }, beginSh1107, defaultPoll, dispAction, dispTest },
  { "is31fl3741", "RGB-Matrix 13x9", "LEDs", { 0x30, 0x31, 0x32, 0x33 }, beginIs31, defaultPoll, is31Action, is31Test },
  { "neoslider", "NeoSlider", "Eingabe", { 0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37 }, beginSlider, pollSlider, sliderAction, defaultTest },
  { "encoder", "Rotary Encoder", "Eingabe", { 0x36, 0x37, 0x38, 0x39, 0x3A, 0x3B, 0x3C, 0x3D }, beginEncoder, pollEncoder, encoderAction, defaultTest },
  { "mpr121", "MPR121 Touch", "Eingabe", { 0x5A, 0x5B, 0x5C, 0x5D }, beginMpr, pollMpr, NULL, defaultTest },
  { "sht40", "SHT40 Temp/Feuchte", "Sensoren", { 0x44 }, beginSht, pollSht, shtAction, shtTest },
  { "veml7700", "VEML7700 Licht", "Sensoren", { 0x10 }, beginVeml, pollVeml, NULL, defaultTest },
  { "vl6180x", "VL6180X Distanz", "Sensoren", { 0x29 }, beginVl, pollVl, NULL, defaultTest },
  { "icm20948", "ICM-20948 IMU", "Sensoren", { 0x69, 0x68 }, beginIcm, pollIcm, icmAction, icmTest },
  { "lps33hw", "LPS33HW Druck", "Sensoren", { 0x5D, 0x5C }, beginLps, pollLps, NULL, lpsTest },
  { "st25dv", "ST25DV16K NFC", "Sensoren", { 0x53 }, beginSt, pollSt, stAction, stTest },
  { "pcf8574", "PCF8574 GPIO", "Bus", { 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27 }, beginPcf, pollPcf, pcfAction, defaultTest },
  { "pca9546", "PCA9546 Mux", "Bus", { 0x70, 0x71, 0x72, 0x73, 0x74, 0x75, 0x76, 0x77 }, beginMux, pollMux, NULL, muxTest },
};
#define DRV_COUNT ( sizeof kDrv / sizeof kDrv[0] )

static const drv_t * drvFor( const char * t_type ) {

  for ( size_t k = 0; k < DRV_COUNT; ++k ) {

    if ( !strcmp( kDrv[k].type, t_type ) ) {

      return &kDrv[k];
    }
  }
  return NULL;
}

// ================================================================ registry
static dev_s * find( const char * t_id ) {

  for ( int k = 0; k < m_n; ++k ) {

    if ( !strcmp( m_dev[k].id, t_id ) ) {

      return &m_dev[k];
    }
  }
  return NULL;
}

static void clearAll( void ) {

  for ( int k = 0; k < m_n; ++k ) {

    if ( m_dev[k].drv && ( m_dev[k].drv->begin == beginSsd64 || m_dev[k].drv->begin == beginSsd32 ||
                           m_dev[k].drv->begin == beginSh1107 ) ) {

      free( m_dev[k].u.disp.fb );
    }
    memset( &m_dev[k], 0, sizeof m_dev[k] );
  }
  m_n = 0;
  i2cSetMux( 0 );
}

static bool tryBegin( dev_s * t_d ) {

  if ( !i2cPowered() ) {

    t_d->st = "off";
    return false;
  }
  if ( !i2cProbe( t_d->addr, t_d->ch ) ) {

    t_d->st    = "missing";
    t_d->begun = false;
    return false;
  }
  t_d->begun = t_d->drv->begin( t_d );
  t_d->st    = t_d->begun ? "ok" : "wrong";
  t_d->fails = 0;
  return t_d->begun;
}

static void emitDev( dev_s * t_d, cJSON * t_v ) {

  cJSON * d = cJSON_CreateObject();
  cJSON_AddStringToObject( d, "t", "dev" );
  cJSON_AddStringToObject( d, "id", t_d->id );
  cJSON_AddStringToObject( d, "st", t_d->st );
  if ( t_v ) {

    cJSON_AddItemToObject( d, "v", t_v );
  }
  emit( d );
  cJSON_Delete( d );
}

static void save( void ) {

  cJSON * a = cJSON_CreateArray();
  for ( int k = 0; k < m_n; ++k ) {

    cJSON * o = cJSON_CreateObject();
    cJSON_AddStringToObject( o, "id", m_dev[k].id );
    cJSON_AddStringToObject( o, "type", m_dev[k].drv->type );
    cJSON_AddNumberToObject( o, "addr", m_dev[k].addr );
    cJSON_AddNumberToObject( o, "mux", m_dev[k].ch );
    cJSON_AddStringToObject( o, "name", m_dev[k].name );
    cJSON_AddItemToArray( a, o );
  }
  char * s = cJSON_PrintUnformatted( a );
  if ( s ) {

    settingsSetStr( "devs", s );
    free( s );
  }
  cJSON_Delete( a );
}

// empty string if OK, else reason
static void conflicts( const cJSON * t_devs, char * t_err, size_t t_max ) {

  t_err[0]        = 0;
  bool    haveMux = false;
  uint8_t muxAddr = 0;
  const cJSON * d;
  cJSON_ArrayForEach( d, t_devs ) {

    if ( !strcmp( jStr( d, "type", "" ), "pca9546" ) ) {

      haveMux = true;
      muxAddr = (uint8_t)jNum( d, "addr", 0x70 );
    }
  }
  int ia = 0;
  const cJSON * a;
  cJSON_ArrayForEach( a, t_devs ) {

    const char *  ta  = jStr( a, "type", "" );
    const drv_t * drv = drvFor( ta );
    const char *  id  = jStr( a, "id", "?" );
    if ( !drv ) {

      snprintf( t_err, t_max, "unknown type: %s", ta );
      return;
    }
    uint8_t aa = (uint8_t)jNum( a, "addr", drv->addrs[0] );
    int     ma = (int)jNum( a, "mux", -1 );
    if ( ma >= 0 && !haveMux ) {

      snprintf( t_err, t_max, "%s: mux channel without PCA9546", id );
      return;
    }
    if ( INA237_ADDR == aa ) {

      snprintf( t_err, t_max, "%s: 0x45 is the onboard INA237", id );
      return;
    }
    if ( haveMux && aa == muxAddr && strcmp( ta, "pca9546" ) ) {

      snprintf( t_err, t_max, "%s: address used by PCA9546", id );
      return;
    }
    int ib = 0;
    const cJSON * b;
    cJSON_ArrayForEach( b, t_devs ) {

      if ( ib++ <= ia ) {

        continue;
      }
      const drv_t * db = drvFor( jStr( b, "type", "" ) );
      uint8_t       ab = (uint8_t)jNum( b, "addr", db ? db->addrs[0] : 0 );
      int           mb = (int)jNum( b, "mux", -1 );
      if ( aa == ab && ( ma == mb || ma < 0 || mb < 0 ) ) {

        snprintf( t_err, t_max, "0x%02X: %s and %s", aa, id, jStr( b, "id", "?" ) );
        return;
      }
      if ( !strcmp( jStr( b, "id", "" ), id ) ) {

        snprintf( t_err, t_max, "duplicate id %s", id );
        return;
      }
    }
    ia++;
  }
}

static void apply( const cJSON * t_devs ) {

  clearAll();
  for ( int pass = 0; pass < 2; ++pass ) {  // mux first so channel devices can be reached

    const cJSON * o;
    cJSON_ArrayForEach( o, t_devs ) {

      const char * t = jStr( o, "type", "" );
      if ( ( 0 == pass ) != ( 0 == strcmp( t, "pca9546" ) ) || m_n >= MAX_DEV ) {

        continue;
      }
      dev_s * d = &m_dev[m_n++];
      d->drv    = drvFor( t );
      strncpy( d->id, jStr( o, "id", t ), sizeof d->id - 1 );
      strncpy( d->name, jStr( o, "name", "" ), sizeof d->name - 1 );
      d->addr = (uint8_t)jNum( o, "addr", d->drv->addrs[0] );
      d->ch   = (int)jNum( o, "mux", -1 );
      d->st   = "init";
      if ( !strcmp( t, "pca9546" ) ) {

        i2cSetMux( d->addr );
      }
    }
  }
  for ( int k = 0; k < m_n; ++k ) {

    tryBegin( &m_dev[k] );
  }
}

void devicesInit( void ) {

  static char buf[4000];  // NVS string limit
  if ( !settingsGetStr( "devs", buf, sizeof buf ) ) {

    return;
  }
  cJSON * a = cJSON_Parse( buf );
  char    err[96];
  if ( cJSON_IsArray( a ) ) {

    conflicts( a, err, sizeof err );
    if ( !err[0] ) {

      apply( a );
    }
  }
  cJSON_Delete( a );
}

void devicesReinit( void ) {

  for ( int k = 0; k < m_n; ++k ) {

    if ( m_dev[k].drv->begin == beginMux ) {

      i2cSetMux( m_dev[k].addr );
    }
  }
  for ( int k = 0; k < m_n; ++k ) {

    tryBegin( &m_dev[k] );
  }
}

void devicesTypes( cJSON * t_out ) {

  for ( size_t k = 0; k < DRV_COUNT; ++k ) {

    cJSON * o = cJSON_CreateObject();
    cJSON_AddStringToObject( o, "type", kDrv[k].type );
    cJSON_AddStringToObject( o, "name", kDrv[k].name );
    cJSON_AddStringToObject( o, "group", kDrv[k].group );
    cJSON * a = cJSON_AddArrayToObject( o, "addrs" );
    for ( int j = 0; j < 9 && kDrv[k].addrs[j]; ++j ) {

      cJSON_AddItemToArray( a, cJSON_CreateNumber( kDrv[k].addrs[j] ) );
    }
    cJSON_AddItemToArray( t_out, o );
  }
}

void devicesList( cJSON * t_out ) {

  for ( int k = 0; k < m_n; ++k ) {

    cJSON * o = cJSON_CreateObject();
    cJSON_AddStringToObject( o, "id", m_dev[k].id );
    cJSON_AddStringToObject( o, "type", m_dev[k].drv->type );
    cJSON_AddNumberToObject( o, "addr", m_dev[k].addr );
    cJSON_AddNumberToObject( o, "mux", m_dev[k].ch );
    cJSON_AddStringToObject( o, "name", m_dev[k].name );
    cJSON_AddStringToObject( o, "st", m_dev[k].st );
    cJSON_AddItemToArray( t_out, o );
  }
}

bool devicesSet( const cJSON * t_devs, ctx_t * t_ctx ) {

  if ( cJSON_GetArraySize( t_devs ) > MAX_DEV ) {

    return ctxFail( t_ctx, "max %d devices", MAX_DEV );
  }
  char err[96];
  conflicts( t_devs, err, sizeof err );
  if ( err[0] ) {

    return ctxFail( t_ctx, "conflict %s", err );
  }
  apply( t_devs );
  save();
  if ( !i2cPowered() ) {

    ctxWarn( t_ctx, "3V3_EXT off: devices not reachable" );
  }
  devicesList( cJSON_AddArrayToObject( t_ctx->data, "devices" ) );
  return true;
}

bool devicesCmd( const char * t_id, const char * t_action, const cJSON * t_args, ctx_t * t_ctx ) {

  dev_s * d = find( t_id );
  if ( !d ) {

    return ctxFail( t_ctx, "unknown device id" );
  }
  if ( !d->begun && !tryBegin( d ) ) {

    return ctxFail( t_ctx, "device %s", d->st );
  }
  if ( !d->drv->action ) {

    return ctxFail( t_ctx, "device has no actions" );
  }
  return d->drv->action( d, t_action, t_args, t_ctx );
}

bool devicesTest( const char * t_id, ctx_t * t_ctx ) {

  dev_s * d = find( t_id );
  if ( !d ) {

    return ctxFail( t_ctx, "unknown device id" );
  }
  if ( !d->begun && !tryBegin( d ) ) {

    cJSON_AddBoolToObject( t_ctx->data, "pass", false );
    char m[48];
    snprintf( m, sizeof m, "Gerät: %s", d->st );
    cJSON_AddStringToObject( t_ctx->data, "msg", m );
    return true;
  }
  bool pass = d->drv->test( d, t_ctx );
  cJSON_AddBoolToObject( t_ctx->data, "pass", pass );
  return true;
}

void devicesPoll( void ) {

  if ( !m_n || !i2cPowered() ) {

    return;
  }
  uint32_t now = nowMs();
  for ( int tries = 0; tries < m_n; ++tries ) {

    dev_s * d = &m_dev[m_rr];
    m_rr      = ( m_rr + 1 ) % m_n;
    if ( (int32_t)( now - d->next ) < 0 ) {

      continue;
    }
    if ( !d->begun ) {

      d->next           = now + 1000;  // hot-plug retry
      const char * before = d->st;
      tryBegin( d );
      if ( d->st != before ) {

        emitDev( d, NULL );
      }
      return;
    }
    d->next   = now + 200;
    cJSON * v = cJSON_CreateObject();
    bool    ok = d->drv->poll( d, v );
    if ( ok ) {

      d->fails = 0;
      d->st    = "ok";
      emitDev( d, v );
    }
    else {

      cJSON_Delete( v );
      if ( ++d->fails >= 3 ) {

        d->st    = "missing";
        d->begun = false;
      }
      emitDev( d, NULL );
    }
    return;  // one device per loop iteration
  }
}
