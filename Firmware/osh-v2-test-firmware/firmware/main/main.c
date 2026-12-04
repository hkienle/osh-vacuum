// osh-v2-test-firmware – test firmware for the OSH Vacuum Main PCB V2 (see ../../PLAN.md, ../../PROTOCOL.md)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "buttons.h"
#include "devices.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_mac.h"
#include "esp_psram.h"
#include "esp_sleep.h"
#include "esp_system.h"
#include "expport.h"
#include "driver/gpio.h"
#include "i2cbus.h"
#include "ina237.h"
#include "leds.h"
#include "link_ble.h"
#include "link_usb.h"
#include "motsig.h"
#include "nvs_flash.h"
#include "power.h"
#include "proto.h"
#include "sensors.h"
#include "tacho.h"
#include "vac.h"

static char m_name[16];

static const char * resetReason( void ) {

  switch ( esp_reset_reason() ) {

  case ESP_RST_POWERON:   return "poweron";
  case ESP_RST_SW:        return "software";
  case ESP_RST_PANIC:     return "panic";
  case ESP_RST_INT_WDT:
  case ESP_RST_TASK_WDT:
  case ESP_RST_WDT:       return "watchdog";
  case ESP_RST_DEEPSLEEP: return "deepsleep";
  case ESP_RST_BROWNOUT:  return "brownout";
  case ESP_RST_USB:       return "usb";
  default:                return "other";
  }
}

// ---------------------------------------------------------------- telemetry
static void fillTel( cJSON * t ) {

  cJSON_AddNumberToObject( t, "ms", nowMs() );
  cJSON * b = cJSON_AddObjectToObject( t, "bat" );
  bool    v = g.ina.valid;
  jAddNum( b, "v", v ? g.ina.v : NAN, 3 );
  jAddNum( b, "i", v ? g.ina.i : NAN, 3 );
  jAddNum( b, "p", v ? g.ina.p : NAN, 2 );
  jAddNum( b, "ah", v ? g.ah : NAN, 4 );
  jAddNum( b, "wh", v ? g.wh : NAN, 3 );
  jAddNum( b, "vmin", v ? g.vmin : NAN, 3 );
  jAddNum( b, "vmax", v ? g.vmax : NAN, 3 );
  jAddNum( b, "imax", v ? g.imax : NAN, 3 );
  jAddNum( b, "cell", sensorsCellV(), 3 );
  int soc = sensorsSoc();
  jAddNum( b, "soc", soc >= 0 ? soc : NAN, 0 );
  cJSON_AddStringToObject( b, "src", !v ? "unknown" : g.usbOnly ? "usb" : "bat" );
  cJSON_AddNumberToObject( b, "cells", sensorsCells() );

  cJSON * tp = cJSON_AddObjectToObject( t, "temp" );
  jAddNum( tp, "ntc", g.ntcC, 1 );
  jAddNum( tp, "ntc_r", g.ntcR, 0 );
  cJSON_AddStringToObject( tp, "ntc_st", g.ntcSt );
  jAddNum( tp, "ina", v ? g.ina.dieT : NAN, 1 );
  jAddNum( tp, "chip", g.chipC, 1 );

  cJSON * sw = cJSON_AddObjectToObject( t, "sw" );
  cJSON_AddBoolToObject( sw, "3v3ext", powerIsOn( RAIL_3V3 ) );
  cJSON_AddBoolToObject( sw, "5vext", powerIsOn( RAIL_5V ) );
  cJSON_AddBoolToObject( sw, "mot", powerIsOn( RAIL_MOT ) );
  cJSON_AddBoolToObject( sw, "brush", powerIsOn( RAIL_BRUSH ) );
  cJSON_AddStringToObject( sw, "stat", powerStatMode() );
  if ( powerBrushHz() > 0 ) {

    cJSON * bp = cJSON_AddObjectToObject( t, "brush_pwm" );
    cJSON_AddNumberToObject( bp, "hz", powerBrushHz() );
    cJSON_AddNumberToObject( bp, "duty", powerBrushDuty() );
  }
  else {

    cJSON_AddNullToObject( t, "brush_pwm" );
  }
  cJSON_AddBoolToObject( t, "flt", powerFault() );
  cJSON_AddNumberToObject( t, "flt_n", powerFaultCount() );
  cJSON * bt = cJSON_AddObjectToObject( t, "btn" );
  cJSON * bn = cJSON_AddObjectToObject( t, "btn_n" );
  for ( int k = 0; k < BTN_COUNT; ++k ) {

    cJSON_AddBoolToObject( bt, buttonsName( k ), buttonsDown( k ) );
    cJSON_AddNumberToObject( bn, buttonsName( k ), buttonsCount( k ) );
  }
  cJSON * ta = cJSON_AddObjectToObject( t, "tacho" );
  jAddNum( ta, "rpm", g.rpm, 0 );
  jAddNum( ta, "hz", g.tachoHz, 1 );
  cJSON_AddNumberToObject( ta, "ppr", tachoPpr() );
  motsigFill( cJSON_AddObjectToObject( t, "motsig" ) );
  cJSON * sf = cJSON_AddObjectToObject( t, "safety" );
  cJSON_AddBoolToObject( sf, "ocp", powerSafety( "ocp" ) );
  cJSON_AddBoolToObject( sf, "link", powerSafety( "link" ) );
  cJSON_AddNumberToObject( sf, "ocp_a", inaOcpAmps() );
  cJSON * ws = cJSON_AddObjectToObject( t, "ws" );
  cJSON_AddNumberToObject( ws, "n", ledsCount() );
  cJSON_AddNumberToObject( ws, "bright", ledsBright() );
  cJSON_AddStringToObject( ws, "mode", ledsMode() );
  cJSON * ic = cJSON_AddObjectToObject( t, "i2c" );
  cJSON_AddNumberToObject( ic, "hz", i2cSpeed() );
  cJSON_AddNumberToObject( ic, "err", i2cErrors() );
  cJSON_AddBoolToObject( ic, "ina", inaPresent() );
  vacFill( cJSON_AddObjectToObject( t, "vac" ) );
  cJSON_AddBoolToObject( t, "usb", linkConnected( LINK_USB ) );
  cJSON_AddBoolToObject( t, "ble", linkConnected( LINK_BLE ) );
}

// ---------------------------------------------------------------- handlers
static bool hHello( const cJSON * r, ctx_t * c ) {

  (void)r;
  cJSON_AddStringToObject( c->data, "fw", FW_VERSION );
  cJSON_AddStringToObject( c->data, "board", BOARD_NAME );
  cJSON_AddStringToObject( c->data, "name", m_name );
  uint8_t mac[6];
  esp_read_mac( mac, ESP_MAC_WIFI_STA );
  char m[18];
  snprintf( m, sizeof m, "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5] );
  cJSON_AddStringToObject( c->data, "mac", m );
  uint32_t fs = 0;
  esp_flash_get_size( NULL, &fs );
  cJSON_AddNumberToObject( c->data, "flash_mb", fs / ( 1024 * 1024 ) );
  cJSON_AddNumberToObject( c->data, "psram_mb", esp_psram_is_initialized() ? esp_psram_get_size() / ( 1024 * 1024 ) : 0 );
  esp_chip_info_t ci;
  esp_chip_info( &ci );
  cJSON_AddNumberToObject( c->data, "chip_rev", ci.revision );
  cJSON_AddStringToObject( c->data, "reset", resetReason() );
  cJSON_AddNumberToObject( c->data, "uptime_ms", nowMs() );
  cJSON_AddNumberToObject( c->data, "heap", esp_get_free_heap_size() );
  cJSON_AddStringToObject( c->data, "link", linkName( c->link ) );
  return true;
}

static bool hHb( const cJSON * r, ctx_t * c ) { (void)r; (void)c; return true; }

static bool hState( const cJSON * r, ctx_t * c ) {

  (void)r;
  fillTel( cJSON_AddObjectToObject( c->data, "tel" ) );
  devicesList( cJSON_AddArrayToObject( c->data, "devices" ) );
  cJSON * cfg = cJSON_AddObjectToObject( c->data, "cfg" );
  cJSON_AddNumberToObject( cfg, "ntc_b", sensorsNtcB() );
  cJSON_AddNumberToObject( cfg, "ntc_r25", sensorsNtcR25() );
  cJSON_AddNumberToObject( cfg, "cells", sensorsCells() );
  cJSON_AddNumberToObject( cfg, "ina_adcrange", inaAdcRange() );
  vacCfgOut( cJSON_AddObjectToObject( cfg, "vac" ) );
  return true;
}

static void replyNow( const cJSON * r, ctx_t * c ) {

  cJSON *       d  = cJSON_CreateObject();
  const cJSON * id = cJSON_GetObjectItem( r, "id" );
  if ( id ) {

    cJSON_AddItemToObject( d, "id", cJSON_Duplicate( id, true ) );
  }
  cJSON_AddBoolToObject( d, "ok", true );
  emitTo( c->link, d );
  cJSON_Delete( d );
}

static bool hReset( const cJSON * r, ctx_t * c ) {

  powerSoftStopBlocking( "reset" );
  replyNow( r, c );
  delayMs( 100 );
  esp_restart();
  return true;
}

static bool hSleep( const cJSON * r, ctx_t * c ) {

  powerSoftStopBlocking( "sleep" );
  powerEstop( "sleep" );
  if ( inaPresent() ) {

    inaWriteReg( 0x01, 0x0000 );  // ADC_CONFIG mode 0: shutdown (INA237 stays on +3V3)
  }
  for ( int k = 0; k < RAIL_COUNT; ++k ) {

    powerSet( k, false, LINK_NONE, NULL );
  }
  replyNow( r, c );
  delayMs( 200 );
  uint64_t mask = ( 1ULL << PIN_BTN_TRIG ) | ( 1ULL << PIN_BTN_PLUS ) | ( 1ULL << PIN_BTN_MINUS );
  esp_sleep_enable_ext1_wakeup_io( mask, ESP_EXT1_WAKEUP_ANY_LOW );
  esp_deep_sleep_start();
  return true;
}

static bool hEstop( const cJSON * r, ctx_t * c ) {

  (void)r;
  (void)c;
  powerEstop( "estop" );
  return true;
}

static bool hSw( const cJSON * r, ctx_t * c ) {

  const char * n = jStr( r, "name", "" );
  rail_t       rail;
  if ( !strcmp( n, "3v3ext" ) ) rail = RAIL_3V3;
  else if ( !strcmp( n, "5vext" ) ) rail = RAIL_5V;
  else if ( !strcmp( n, "mot" ) ) rail = RAIL_MOT;
  else if ( !strcmp( n, "brush" ) ) rail = RAIL_BRUSH;
  else if ( !strcmp( n, "stat" ) ) {

    const char * mode = jStr( r, "mode", jBool( r, "on", false ) ? "on" : "off" );
    powerStat( mode, (float)jNum( r, "hz", 2 ) );
    return true;
  }
  else {

    return ctxFail( c, "name: 3v3ext|5vext|mot|brush|stat" );
  }
  if ( !jIsBool( r, "on" ) ) {

    return ctxFail( c, "on: bool" );
  }
  if ( RAIL_MOT == rail ) {

    powerCancelSoftStop();  // explicit MOT command from a client wins over a pending soft stop
  }
  return powerSet( rail, jBool( r, "on", false ), c->link, c );
}

static bool hBrushPwm( const cJSON * r, ctx_t * c ) {

  if ( jBool( r, "off", false ) ) {

    powerBrushPwmOff();
    return true;
  }
  return powerBrushPwm( (float)jNum( r, "hz", 50 ), (float)jNum( r, "duty", 0 ), c->link, c );
}

static bool hSafety( const cJSON * r, ctx_t * c ) {

  if ( jIsNum( r, "ocp_a" ) ) {

    float a = (float)jNum( r, "ocp_a", 20 );
    if ( a < 0.5f || a > 40.0f ) {

      return ctxFail( c, "ocp_a 0.5..40" );
    }
    if ( !inaSetOcp( a ) ) {

      ctxWarn( c, "INA237 not reachable, limit applied when it is" );
    }
  }
  if ( jIsStr( r, "name" ) ) {

    const char * n = jStr( r, "name", "" );
    if ( strcmp( n, "ocp" ) && strcmp( n, "link" ) ) {

      return ctxFail( c, "name: ocp|link" );
    }
    bool on = jBool( r, "on", true );
    powerSetSafety( n, on );
    if ( !on ) {

      ctxWarn( c, "safety %s is off", n );
    }
  }
  cJSON_AddBoolToObject( c->data, "ocp", powerSafety( "ocp" ) );
  cJSON_AddBoolToObject( c->data, "link", powerSafety( "link" ) );
  cJSON_AddNumberToObject( c->data, "ocp_a", inaOcpAmps() );
  return true;
}

static bool hInaCfg( const cJSON * r, ctx_t * c ) {

  if ( !inaSetAdc( (int)jNum( r, "adcrange", -1 ), (int)jNum( r, "avg", 0 ), (int)jNum( r, "ct_us", 0 ) ) ) {

    return ctxFail( c, "INA237 not reachable (3V3_EXT on?)" );
  }
  return true;
}

static bool hInaReset( const cJSON * r, ctx_t * c ) {

  (void)r;
  (void)c;
  sensorsResetAcc();
  return true;
}

static bool hInaRegs( const cJSON * r, ctx_t * c ) {

  (void)r;
  static const uint8_t regs[] = { 0x00, 0x01, 0x02, 0x04, 0x05, 0x06, 0x07, 0x08, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10, 0x11, 0x3E, 0x3F };
  for ( size_t k = 0; k < sizeof regs; ++k ) {

    uint16_t v;
    char     key[6];
    snprintf( key, sizeof key, "0x%02X", regs[k] );
    if ( !inaReadReg( regs[k], &v ) ) {

      return ctxFail( c, "INA237 not reachable" );
    }
    cJSON_AddNumberToObject( c->data, key, v );
  }
  return true;
}

// Alert path test without load current: raise the bus-undervoltage limit above VBUS, PWR_FLT_N must go low,
// then restore. MOT/BRUSH get cut by the fault ISR if the ocp safety is on.
static bool hInaAlertTest( const cJSON * r, ctx_t * c ) {

  (void)r;
  if ( !inaPresent() ) {

    return ctxFail( c, "INA237 not reachable (3V3_EXT on?)" );
  }
  if ( powerIsOn( RAIL_MOT ) || powerIsOn( RAIL_BRUSH ) ) {

    ctxWarn( c, "MOT/BRUSH will be cut by the fault" );
  }
  bool before = 0 == gpio_get_level( PIN_PWR_FLT_N );
  inaWriteReg( 0x0F, 0x7FFF );
  bool     low = false;
  uint32_t t0  = nowMs();
  while ( nowMs() - t0 < 200 && !low ) {

    low = 0 == gpio_get_level( PIN_PWR_FLT_N );
    delayMs( 1 );
  }
  uint16_t diag = inaReadDiag();
  bool     restored = false;
  for ( int k = 0; k < 3 && !restored; ++k ) {

    uint16_t buvl = 0xFFFF;
    restored      = inaWriteReg( 0x0F, 0x0000 ) && inaReadReg( 0x0F, &buvl ) && 0 == buvl;
  }
  if ( !restored ) {

    ctxWarn( c, "BUVL restore failed: PWR_FLT_N may stay low, run ina.cfg" );
  }
  bool released = false;
  t0            = nowMs();
  while ( nowMs() - t0 < 200 && !released ) {

    inaReadDiag();
    released = 1 == gpio_get_level( PIN_PWR_FLT_N );
    delayMs( 1 );
  }
  cJSON_AddBoolToObject( c->data, "before_low", before );
  cJSON_AddBoolToObject( c->data, "low_seen", low );
  cJSON_AddBoolToObject( c->data, "released", released );
  cJSON_AddNumberToObject( c->data, "diag", diag );
  cJSON_AddBoolToObject( c->data, "restored", restored );
  cJSON_AddBoolToObject( c->data, "pass", !before && low && released && restored );
  return true;
}

static bool hBatCfg( const cJSON * r, ctx_t * c ) {

  int n = (int)jNum( r, "cells", 0 );
  if ( n < 3 || n > 7 ) {

    return ctxFail( c, "cells 3..7" );
  }
  sensorsSetCells( n );
  return true;
}

static bool hNtcCfg( const cJSON * r, ctx_t * c ) {

  (void)c;
  sensorsSetNtc( (float)jNum( r, "b", 0 ), (float)jNum( r, "r25", 0 ) );
  return true;
}

static bool hWs( const cJSON * r, ctx_t * c ) {

  if ( !powerIsOn( RAIL_5V ) ) {

    ctxWarn( c, "5V_EXT off: strip and level shifter unpowered" );
  }
  char     err[64] = "";
  uint32_t rgb     = (uint32_t)strtoul( jStr( r, "rgb", "000000" ), NULL, 16 );
  if ( !ledsCmd( jStr( r, "mode", "" ), (int)jNum( r, "n", 0 ), (int)jNum( r, "bright", -1 ), rgb, (int)jNum( r, "i", -1 ), err ) ) {

    return ctxFail( c, "%s", err );
  }
  return true;
}

static bool hMotMode( const cJSON * r, ctx_t * c ) { powerCancelSoftStop(); return motsigSetMode( jStr( r, "mode", "" ), c->link, c ); }
static bool hMotPwm( const cJSON * r, ctx_t * c ) { powerCancelSoftStop(); return motsigPwm( (float)jNum( r, "freq", -1 ), (float)jNum( r, "duty", -1 ), c ); }
static bool hMotServo( const cJSON * r, ctx_t * c ) { powerCancelSoftStop(); return motsigServo( (float)jNum( r, "us", -1 ), (float)jNum( r, "hz", -1 ), c ); }
static bool hMotUart( const cJSON * r, ctx_t * c ) { return motsigUart( (uint32_t)jNum( r, "baud", 0 ), jStr( r, "fmt", "" ), c ); }
static bool hMotXiaomi( const cJSON * r, ctx_t * c ) { powerCancelSoftStop(); return motsigXiaomi( jStr( r, "level", "" ), c ); }
static bool hMotLevels( const cJSON * r, ctx_t * c ) { (void)r; motsigLevels( c->data ); return true; }
static bool hMotTestSig( const cJSON * r, ctx_t * c ) { return motsigTestSignal( jBool( r, "force", false ), c ); }

static bool hMotTx( const cJSON * r, ctx_t * c ) {

  uint8_t buf[128];
  size_t  n = 0;
  if ( jIsStr( r, "hex" ) ) {

    const char * h = jStr( r, "hex", "" );
    while ( h[0] && h[1] && n < sizeof buf ) {

      char b[3] = { h[0], h[1], 0 };
      buf[n++]  = (uint8_t)strtoul( b, NULL, 16 );
      h += 2;
      while ( ' ' == *h ) h++;
    }
  }
  else if ( jIsStr( r, "txt" ) ) {

    const char * t = jStr( r, "txt", "" );
    n              = strlen( t ) < sizeof buf ? strlen( t ) : sizeof buf;
    memcpy( buf, t, n );
  }
  else {

    return ctxFail( c, "hex or txt" );
  }
  return motsigTx( buf, n, c );
}

static bool hTachoCfg( const cJSON * r, ctx_t * c ) {

  (void)c;
  tachoSetPpr( (int)jNum( r, "ppr", 0 ) );
  return true;
}

static bool hI2cScan( const cJSON * r, ctx_t * c ) {

  (void)r;
  if ( !i2cPowered() ) {

    ctxWarn( c, "3V3_EXT was off: switched on for the scan" );
    powerSet( RAIL_3V3, true, c->link, NULL );
  }
  int sda, scl;
  i2cLevels( &sda, &scl );
  cJSON * bus = cJSON_AddObjectToObject( c->data, "bus" );
  cJSON_AddNumberToObject( bus, "sda", sda );
  cJSON_AddNumberToObject( bus, "scl", scl );
  if ( !sda || !scl ) {

    ctxWarn( c, "bus line held low" );
  }
  uint8_t mux0 = i2cMuxAddr();
  if ( mux0 ) {

    uint8_t off = 0;
    i2cWrite( mux0, &off, 1, -1 );  // all channels off so the root scan sees only the main bus
    i2cSetMux( mux0 );
  }
  else {

    for ( uint8_t a = 0x70; a <= 0x77; ++a ) {  // unknown mux: switch any responding PCA9546 off

      uint8_t off = 0;
      if ( i2cProbe( a, -1 ) ) {

        i2cWrite( a, &off, 1, -1 );
      }
    }
  }
  uint8_t found[112];
  int     n    = i2cScan( -1, found, 112 );
  cJSON * root = cJSON_AddArrayToObject( c->data, "root" );
  uint8_t mux  = i2cMuxAddr();
  for ( int k = 0; k < n; ++k ) {

    cJSON_AddItemToArray( root, cJSON_CreateNumber( found[k] ) );
    if ( !mux && found[k] >= 0x70 && found[k] <= 0x77 ) {

      mux = found[k];
    }
  }
  if ( mux ) {

    uint8_t rootList[112];
    memcpy( rootList, found, n > 0 ? n : 0 );
    int     rootN = n;
    uint8_t prev  = i2cMuxAddr();
    i2cSetMux( mux );
    cJSON * mo = cJSON_AddObjectToObject( c->data, "mux" );
    cJSON_AddNumberToObject( mo, "addr", mux );
    for ( int ch = 0; ch < 4; ++ch ) {

      int     m = i2cScan( ch, found, 112 );
      char    key[2] = { (char)( '0' + ch ), 0 };
      cJSON * a = cJSON_AddArrayToObject( mo, key );
      for ( int k = 0; k < m; ++k ) {

        bool onRoot = false;
        for ( int j = 0; j < rootN; ++j ) {

          onRoot |= rootList[j] == found[k];
        }
        if ( !onRoot ) {

          cJSON_AddItemToArray( a, cJSON_CreateNumber( found[k] ) );
        }
      }
    }
    uint8_t off = 0;
    i2cWrite( mux, &off, 1, -1 );
    i2cSetMux( prev );
  }
  return true;
}

static bool hI2cSpeed( const cJSON * r, ctx_t * c ) {

  uint32_t hz = (uint32_t)jNum( r, "hz", 0 );
  if ( 100000 != hz && 400000 != hz ) {

    return ctxFail( c, "hz: 100000|400000" );
  }
  i2cSetSpeed( hz );
  return true;
}

static bool hI2cRecover( const cJSON * r, ctx_t * c ) {

  (void)r;
  i2cRecover();
  int sda, scl;
  i2cLevels( &sda, &scl );
  cJSON_AddNumberToObject( c->data, "sda", sda );
  cJSON_AddNumberToObject( c->data, "scl", scl );
  return true;
}

static bool hDevTypes( const cJSON * r, ctx_t * c ) {

  (void)r;
  devicesTypes( cJSON_AddArrayToObject( c->data, "types" ) );
  return true;
}

static bool hDevList( const cJSON * r, ctx_t * c ) {

  (void)r;
  devicesList( cJSON_AddArrayToObject( c->data, "devices" ) );
  return true;
}

static bool hDevSet( const cJSON * r, ctx_t * c ) {

  const cJSON * d = cJSON_GetObjectItem( r, "devices" );
  if ( !cJSON_IsArray( d ) ) {

    return ctxFail( c, "devices: array" );
  }
  return devicesSet( d, c );
}

static bool hDevCmd( const cJSON * r, ctx_t * c ) { return devicesCmd( jStr( r, "dev", "" ), jStr( r, "action", "" ), r, c ); }
static bool hDevTest( const cJSON * r, ctx_t * c ) { return devicesTest( jStr( r, "dev", "" ), c ); }
static bool hVacCfg( const cJSON * r, ctx_t * c ) { return vacConfigure( r, c ); }
static bool hVac( const cJSON * r, ctx_t * c ) { return vacEnable( jBool( r, "on", false ), c ); }
static bool hExpLoop( const cJSON * r, ctx_t * c ) { (void)r; return expLoopTest( c ); }

// ---------------------------------------------------------------- main
void app_main( void ) {

  powerInit();  // all outputs low first (BRUSH_EN strapping pin was sampled before this)

  esp_err_t e = nvs_flash_init();
  if ( ESP_ERR_NVS_NO_FREE_PAGES == e || ESP_ERR_NVS_NEW_VERSION_FOUND == e ) {

    nvs_flash_erase();
    nvs_flash_init();
  }
  protoInit();
  usbLinkInit();
  buttonsInit();
  tachoInit();
  motsigInit();
  ledsInit();
  sensorsInit();
  i2cInit();

  uint8_t mac[6];
  esp_read_mac( mac, ESP_MAC_BT );
  snprintf( m_name, sizeof m_name, "OSH-V2-%02X%02X", mac[4], mac[5] );
  bleLinkInit( m_name );

  // 3V3_EXT on by default: INA237 (battery), NTC and the overcurrent alert need it
  powerSet( RAIL_3V3, true, LINK_LOCAL, NULL );
  devicesInit();
  vacInit();

  protoRegister( "hello", hHello );
  protoRegister( "hb", hHb );
  protoRegister( "state", hState );
  protoRegister( "reset", hReset );
  protoRegister( "sleep", hSleep );
  protoRegister( "estop", hEstop );
  protoRegister( "sw", hSw );
  protoRegister( "brush.pwm", hBrushPwm );
  protoRegister( "safety", hSafety );
  protoRegister( "ina.cfg", hInaCfg );
  protoRegister( "ina.reset", hInaReset );
  protoRegister( "ina.regs", hInaRegs );
  protoRegister( "ina.alerttest", hInaAlertTest );
  protoRegister( "bat.cfg", hBatCfg );
  protoRegister( "ntc.cfg", hNtcCfg );
  protoRegister( "ws", hWs );
  protoRegister( "motsig.mode", hMotMode );
  protoRegister( "motsig.pwm", hMotPwm );
  protoRegister( "motsig.servo", hMotServo );
  protoRegister( "motsig.uart", hMotUart );
  protoRegister( "motsig.tx", hMotTx );
  protoRegister( "motsig.xiaomi", hMotXiaomi );
  protoRegister( "motsig.levels", hMotLevels );
  protoRegister( "motsig.testsig", hMotTestSig );
  protoRegister( "tacho.cfg", hTachoCfg );
  protoRegister( "i2c.scan", hI2cScan );
  protoRegister( "i2c.speed", hI2cSpeed );
  protoRegister( "i2c.recover", hI2cRecover );
  protoRegister( "dev.types", hDevTypes );
  protoRegister( "dev.list", hDevList );
  protoRegister( "dev.set", hDevSet );
  protoRegister( "dev.cmd", hDevCmd );
  protoRegister( "dev.test", hDevTest );
  protoRegister( "vac.cfg", hVacCfg );
  protoRegister( "vac", hVac );
  protoRegister( "exp.loop", hExpLoop );

  logMsg( 'i', "boot %s fw %s reset %s", m_name, FW_VERSION, resetReason() );

  uint32_t lastUsb = 0, lastBle = 0;
  while ( true ) {

    protoPoll();
    powerPoll();
    sensorsPoll();
    buttonsPoll();
    tachoPoll();
    motsigPoll();
    ledsPoll();
    vacPoll();
    devicesPoll();

    uint32_t now    = nowMs();
    bool     usbDue = now - lastUsb >= 100 && linkConnected( LINK_USB );
    bool     bleDue = now - lastBle >= 200 && linkConnected( LINK_BLE );
    if ( usbDue || bleDue ) {

      cJSON * d = cJSON_CreateObject();
      cJSON_AddStringToObject( d, "t", "tel" );
      fillTel( d );
      if ( usbDue ) {

        emitTo( LINK_USB, d );
        lastUsb = now;
      }
      if ( bleDue ) {

        emitTo( LINK_BLE, d );
        lastBle = now;
      }
      cJSON_Delete( d );
    }
    delayMs( 1 );
  }
}
