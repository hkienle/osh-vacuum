// drv_desc.c – Node type descriptor of a driver (PLAN §4.5 "Devices", §5.4 step 7): the driver's ports and
// parameters plus the instance parameters (I2C: addr, mux_ch; SPI: cs unless IO2 is D/C; UART: none) and the screens'
// parameters for displays, the display inputs, the `driver` block and the bus resources. Checked with the same rules
// as native descriptors. Code packages (M23 contract §2.9) add a `code` block; logic packages are category "custom".
#include <stdio.h>
#include <string.h>

#include "base/json.h"
#include "driver/drv_build.h"
#include "driver/drv_display.h"
#include "driver/drv_load.h"
#include "graph/descriptor.h"

static void copyIf( cJSON * t_dst, const cJSON * t_src, const char * t_key ) {

  const cJSON * v = jsonGet( t_src, t_key );
  if ( v ) {

    jsonAdd( t_dst, t_key, cJSON_Duplicate( v, true ) );
  }
}

static cJSON * option( cJSON * t_list, cJSON * t_v, const char * t_label ) {

  cJSON * o = cJSON_CreateObject();
  jsonAdd( o, "v", t_v );
  cJSON_AddStringToObject( o, "label", t_label );
  return jsonPush( t_list, o ) ? o : NULL;
}

static cJSON * param( cJSON * t_params, const char * t_id, const char * t_name, const char * t_type, const char * t_info ) {

  cJSON * p = cJSON_CreateObject();
  cJSON_AddStringToObject( p, "id", t_id );
  cJSON_AddStringToObject( p, "name", t_name );
  cJSON_AddStringToObject( p, "type", t_type );
  cJSON_AddStringToObject( p, "info", t_info );
  return jsonPush( t_params, p ) ? p : NULL;
}

static void addAddrParam( cJSON * t_params, const drv_model_t * t_m ) {

  cJSON * p    = param( t_params, "addr", "I2C address", "addr", "Set by the jumpers or solder pads of the breakout." );
  cJSON * opts = cJSON_AddArrayToObject( p, "options" );
  char    text[8];
  snprintf( text, sizeof text, "0x%02X", t_m->addrs[0] );
  cJSON_AddStringToObject( p, "default", text );
  for ( uint8_t k = 0; k < t_m->addrCount; ++k ) {

    snprintf( text, sizeof text, "0x%02X", t_m->addrs[k] );
    option( opts, cJSON_CreateString( text ), text );
  }
  cJSON_AddBoolToObject( p, "rebuild", true );
  cJSON_AddBoolToObject( p, "expert", true );
}

static void addInstanceParams( cJSON * t_params, const drv_model_t * t_m ) {

  if ( DRV_BUS_SPI == t_m->bus && !t_m->spi.dc ) {

    cJSON * cs   = param( t_params, "cs", "Chip select", "enum", "The J40 pin wired to the module's CS: IO10 (pin 5) or IO2 (pin 13)." );
    cJSON * opts = cJSON_AddArrayToObject( cs, "options" );
    option( opts, cJSON_CreateString( "io10" ), "IO10" );
    option( opts, cJSON_CreateString( "io2" ), "IO2" );
    cJSON_AddStringToObject( cs, "default", t_m->spi.cs ? "io2" : "io10" );
    cJSON_AddBoolToObject( cs, "rebuild", true );
    cJSON_AddBoolToObject( cs, "expert", true );
  }
  if ( DRV_BUS_I2C != t_m->bus ) {

    return;
  }
  addAddrParam( t_params, t_m );
  cJSON * mux  = param( t_params, "mux_ch", "Multiplexer channel", "enum",
                       "Only with an I2C multiplexer in the configuration: the channel the device is plugged into." );
  cJSON * opts = cJSON_AddArrayToObject( mux, "options" );
  option( opts, cJSON_CreateNumber( -1 ), "None" );
  for ( int ch = 0; ch < 4; ++ch ) {

    char label[12];
    snprintf( label, sizeof label, "Channel %d", ch );
    option( opts, cJSON_CreateNumber( ch ), label );
  }
  cJSON_AddNumberToObject( mux, "default", -1 );
  cJSON_AddBoolToObject( mux, "rebuild", true );
  cJSON_AddBoolToObject( mux, "expert", true );
}

static cJSON * port( cJSON * t_list, const char * t_id, const char * t_name, const char * t_type ) {

  cJSON * p = cJSON_CreateObject();
  cJSON_AddStringToObject( p, "id", t_id );
  cJSON_AddStringToObject( p, "name", t_name );
  cJSON_AddStringToObject( p, "type", t_type );
  return jsonPush( t_list, p ) ? p : NULL;
}

// ---------------------------------------------------------------- display screens (drv_display.h, proposal §3)

static void slotLabel( char * t_out, size_t t_size, uint8_t t_screen, const char * t_name );

// Screen types on this display (those that fit its height), with or without "none".
static bool screenOffered( const drv_model_t * t_m, uint8_t t_type, bool t_none ) {

  return SCR_NONE == t_type ? t_none : scrFits( t_type, t_m->display.height );
}

// Name of slot t_slot (0–3 texts, 4 = bar) of a screen type, NULL when the type does not use it.
static const char * slotName( uint8_t t_type, uint8_t t_slot ) {

  const scr_info_t * i = scrInfo( t_type );
  return t_slot < kScrSlots ? ( t_slot < i->slotCount ? i->slots[t_slot] : NULL ) : i->bar;
}

// { "param": t_param, "is": [types offered for which t_want says yes] }
static cJSON * showIf( const char * t_param, const drv_model_t * t_m, bool ( *t_want )( uint8_t, int ), int t_arg ) {

  cJSON * s  = cJSON_CreateObject();
  cJSON * is = cJSON_CreateArray();
  cJSON_AddStringToObject( s, "param", t_param );
  for ( uint8_t t = SCR_NONE + 1; t < SCR_TYPE_COUNT; ++t ) {

    if ( screenOffered( t_m, t, false ) && t_want( t, t_arg ) ) {

      jsonPush( is, cJSON_CreateString( scrInfo( t )->id ) );
    }
  }
  jsonAdd( s, "is", is );
  return s;
}

static bool anyType( uint8_t t_type, int t_arg ) { return (void)t_type, (void)t_arg, true; }
static bool usesSlot( uint8_t t_type, int t_slot ) { return NULL != slotName( t_type, (uint8_t)t_slot ); }
static bool hasLabels( uint8_t t_type, int t_arg ) { return (void)t_arg, scrInfo( t_type )->labels > 0; }
static bool isType( uint8_t t_type, int t_want ) { return t_type == t_want; }

static void addScreenParams( cJSON * t_params, const drv_model_t * t_m, uint8_t t_k ) {

  char id[12], name[24], prev[12];
  snprintf( id, sizeof id, "screen%u", (unsigned)t_k + 1 );
  slotLabel( name, sizeof name, 0, "Screen" );
  if ( t_k ) {

    snprintf( name, sizeof name, "Screen %u", (unsigned)t_k + 1 );
  }
  cJSON * p    = param( t_params, id, name, "enum",
                        t_k ? "Shown while Show screen is the screen's number." :
                              "What the display shows. A second screen can be shown instead, chosen by Show screen." );
  cJSON * opts = cJSON_AddArrayToObject( p, "options" );
  for ( uint8_t t = 0; t < SCR_TYPE_COUNT; ++t ) {

    if ( screenOffered( t_m, t, t_k > 0 ) ) {

      option( opts, cJSON_CreateString( scrInfo( t )->id ), scrInfo( t )->name );
    }
  }
  cJSON_AddStringToObject( p, "default", t_k ? "none" : "lines" );
  if ( t_k ) {

    snprintf( prev, sizeof prev, "screen%u", (unsigned)t_k );
    jsonAdd( p, "show_if", showIf( prev, t_m, anyType, 0 ) );  // Screen 3 once Screen 2 is used …
  }
  snprintf( id, sizeof id, "labels%u", (unsigned)t_k + 1 );
  slotLabel( name, sizeof name, 0, "Labels" );
  if ( t_k ) {

    snprintf( name, sizeof name, "Screen %u labels", (unsigned)t_k + 1 );
  }
  p = param( t_params, id, name, "text", "Names shown with the values, separated by commas: Speed, Battery." );
  cJSON_AddStringToObject( p, "default", "" );
  snprintf( prev, sizeof prev, "screen%u", (unsigned)t_k + 1 );
  jsonAdd( p, "show_if", showIf( prev, t_m, hasLabels, 0 ) );
  snprintf( id, sizeof id, "icon%u", (unsigned)t_k + 1 );
  slotLabel( name, sizeof name, 0, "Icon" );
  if ( t_k ) {

    snprintf( name, sizeof name, "Screen %u icon", (unsigned)t_k + 1 );
  }
  p    = param( t_params, id, name, "enum", "The symbol beside the text." );
  opts = cJSON_AddArrayToObject( p, "options" );
  static const char * const kLabels[] = { "Battery", "Temperature", "Warning", "Fan", "Light", "Check", "Lock" };
  for ( uint8_t k = 0; scrIconId( k ); ++k ) {

    option( opts, cJSON_CreateString( scrIconId( k ) ), kLabels[k] );
  }
  cJSON_AddStringToObject( p, "default", "warning" );
  jsonAdd( p, "show_if", showIf( prev, t_m, isType, SCR_ICON ) );
}

static void addDisplayParams( cJSON * t_params, const drv_model_t * t_m ) {

  for ( uint8_t k = 0; k < kScrMax; ++k ) {

    addScreenParams( t_params, t_m, k );
  }
  cJSON * dec  = param( t_params, "decimals", "Decimals", "enum",
                        "Numbers show the decimals of the output wired to them; this shows them with a fixed number." );
  cJSON * opts = cJSON_AddArrayToObject( dec, "options" );
  option( opts, cJSON_CreateNumber( -1 ), "As wired" );
  for ( int k = 0; k <= 3; ++k ) {

    char label[4];
    snprintf( label, sizeof label, "%d", k );
    option( opts, cJSON_CreateNumber( k ), label );
  }
  cJSON_AddNumberToObject( dec, "default", -1 );
  cJSON_AddBoolToObject( dec, "expert", true );
  cJSON * size = param( t_params, "text_size", "Text size", "enum", "Four lines: large text shows fewer characters per line." );
  opts         = cJSON_AddArrayToObject( size, "options" );
  option( opts, cJSON_CreateNumber( 1 ), "Small" );
  option( opts, cJSON_CreateNumber( 2 ), "Large" );
  cJSON_AddNumberToObject( size, "default", 1 );
}

// "2 · Number" for the slots of screens 2–4, "Number" for those of screen 1.
static void slotLabel( char * t_out, size_t t_size, uint8_t t_screen, const char * t_name ) {

  if ( t_screen ) {

    snprintf( t_out, t_size, "%u · %s", (unsigned)t_screen + 1, t_name );
  } else {

    snprintf( t_out, t_size, "%s", t_name );
  }
}

// One input slot: shown while its screen uses it, named for what it shows there. The name used by most of those
// screens is the port's name; "names" holds the others.
static void slotPort( cJSON * t_list, const drv_model_t * t_m, uint8_t t_screen, uint8_t t_slot ) {

  char id[8], param[12], label[32];
  drvDisplayPortId( t_screen, t_slot, id, sizeof id );
  snprintf( param, sizeof param, "screen%u", (unsigned)t_screen + 1 );
  const char * best      = slotName( SCR_LINES, t_slot );
  int          bestCount = 0;
  for ( uint8_t a = SCR_NONE + 1; a < SCR_TYPE_COUNT; ++a ) {

    const char * name = slotName( a, t_slot );
    int          n    = 0;
    for ( uint8_t b = SCR_NONE + 1; name && screenOffered( t_m, a, false ) && b < SCR_TYPE_COUNT; ++b ) {

      n += screenOffered( t_m, b, false ) && slotName( b, t_slot ) && 0 == strcmp( name, slotName( b, t_slot ) );
    }
    if ( n > bestCount ) {

      best      = name;
      bestCount = n;
    }
  }
  slotLabel( label, sizeof label, t_screen, best );
  cJSON * p = port( t_list, id, label, t_slot < kScrSlots ? "text" : "num" );
  if ( t_slot >= kScrSlots ) {

    cJSON_AddStringToObject( p, "unit", "%" );
    jsonAdd( p, "range", cJSON_CreateIntArray( ( const int[] ){ 0, 100 }, 2 ) );
  }
  jsonAdd( p, "show_if", showIf( param, t_m, usesSlot, t_slot ) );
  cJSON * by = cJSON_CreateObject();
  for ( uint8_t t = SCR_NONE + 1; t < SCR_TYPE_COUNT; ++t ) {

    const char * name = slotName( t, t_slot );
    if ( screenOffered( t_m, t, false ) && name && 0 != strcmp( name, best ) ) {

      slotLabel( label, sizeof label, t_screen, name );
      cJSON_AddStringToObject( by, scrInfo( t )->id, label );
    }
  }
  if ( by && by->child ) {

    cJSON * names = cJSON_AddObjectToObject( p, "names" );
    cJSON_AddStringToObject( names, "param", param );
    jsonAdd( names, "by", by );
  } else {

    cJSON_Delete( by );
  }
}

static cJSON * displayInputs( const drv_model_t * t_m ) {

  cJSON * list = cJSON_CreateArray();
  for ( uint8_t k = 0; k < kDrvDispShow; ++k ) {

    slotPort( list, t_m, k / kDrvDispSlots, k % kDrvDispSlots );
  }
  cJSON * show = port( list, "show", "Show screen", "num" );
  jsonAdd( show, "range", cJSON_CreateIntArray( ( const int[] ){ 1, kScrMax }, 2 ) );
  cJSON_AddNumberToObject( show, "default", 1 );
  cJSON_AddStringToObject( show, "info", "The screen shown, 1–4. A screen that is not used shows Screen 1." );
  jsonAdd( show, "show_if", showIf( "screen2", t_m, anyType, 0 ) );
  cJSON * on = port( list, "on", "On", "bool" );
  cJSON_AddBoolToObject( on, "default", true );
  return list;
}

// The `code` block of a package: {abi, backend, bytes, sha256, period_ms} (bytes 0 and sha256 "" when native).
static cJSON * codeBlock( const drv_model_t * t_m ) {

  bool    native = DRV_CODE_NATIVE == t_m->backend;
  cJSON * c      = cJSON_CreateObject();
  cJSON_AddNumberToObject( c, "abi", 1 );
  cJSON_AddStringToObject( c, "backend", native ? "native" : "wasm" );
  cJSON_AddNumberToObject( c, "bytes", native ? 0 : t_m->wasmBytes );
  cJSON_AddStringToObject( c, "sha256", native ? "" : t_m->sha256 );
  cJSON_AddNumberToObject( c, "period_ms", t_m->periodMs );
  return c;
}

static cJSON * driverBlock( const cJSON * t_root, const drv_model_t * t_m ) {

  static const char * const kBus[] = { "i2c", "spi", "uart" };
  cJSON *                   d      = cJSON_CreateObject();
  cJSON *                   bus    = DRV_BUS_NONE == t_m->bus ? NULL : cJSON_Duplicate( jsonGet( t_root, kBus[t_m->bus] ), true );
  cJSON_DeleteItemFromObjectCaseSensitive( bus, "speed" );
  cJSON_AddStringToObject( d, "id", t_m->id );
  cJSON_AddStringToObject( d, "version", t_m->version );
  cJSON_AddStringToObject( d, "kind", t_m->kind );
  copyIf( d, t_root, "vendor" );
  copyIf( d, t_root, "links" );
  if ( bus ) {

    jsonAdd( d, kBus[t_m->bus], bus );
  }
  if ( t_m->isDisplay ) {

    cJSON * disp = cJSON_AddObjectToObject( d, "display" );
    cJSON_AddNumberToObject( disp, "width", t_m->display.width );
    cJSON_AddNumberToObject( disp, "height", t_m->display.height );
  }
  if ( t_m->actuator ) {

    cJSON_AddStringToObject( cJSON_AddObjectToObject( d, "actuator" ), "moves", drvStr( t_m, t_m->moves ) );
  }
  if ( t_m->commands ) {

    cJSON_AddBoolToObject( d, "commands", true );  // sends bytes on J40 (or runs opaque code): commands the device
  }
  if ( t_m->isCode ) {

    jsonAdd( d, "code", codeBlock( t_m ) );
  }
  return d;
}

void drvModelSetBackend( drv_model_t * t_m, uint8_t t_backend, uint32_t t_bytes ) {

  t_m->backend   = t_backend;
  t_m->wasmBytes = DRV_CODE_NATIVE == t_backend ? 0 : t_bytes;
  cJSON * d      = jsonGet( t_m->descriptor, "driver" ) ? (cJSON *)jsonGet( t_m->descriptor, "driver" ) : NULL;
  if ( d && t_m->isCode ) {

    cJSON_DeleteItemFromObjectCaseSensitive( d, "code" );
    jsonAdd( d, "code", codeBlock( t_m ) );
  }
}

// I2C: the address on its segment (and the aux addresses). SPI: the chip select, and IO2 as D/C. UART: the J40
// UART, and IO2 as the RS-485 direction pin.
static cJSON * resources( const drv_model_t * t_m ) {

  cJSON * list = cJSON_CreateArray();
  if ( DRV_BUS_SPI == t_m->bus ) {

    jsonPush( list, cJSON_CreateString( t_m->spi.dc ? "spi:cs:io10" : "spi:cs:{cs}" ) );
  }
  if ( DRV_BUS_UART == t_m->bus ) {

    jsonPush( list, cJSON_CreateString( "uart:j40" ) );
  }
  if ( ( DRV_BUS_SPI == t_m->bus && t_m->spi.dc ) || ( DRV_BUS_UART == t_m->bus && t_m->uart.rs485 ) ) {

    jsonPush( list, cJSON_CreateString( "pin:io2" ) );
  }
  if ( DRV_BUS_I2C != t_m->bus ) {

    return list;
  }
  jsonPush( list, cJSON_CreateString( "i2c:{mux_ch}:{addr}" ) );
  for ( uint8_t k = 0; k < t_m->auxCount; ++k ) {

    char res[32];
    snprintf( res, sizeof res, "i2c:{mux_ch}:0x%02X", t_m->aux[k] );
    jsonPush( list, cJSON_CreateString( res ) );
  }
  return list;
}

// A failed allocation leaves parts out (without leaking them); drvLoad notices it by memFailCount and refuses the driver.
static cJSON * describe( const cJSON * t_root, const drv_model_t * t_m ) {

  cJSON * d = cJSON_CreateObject();
  cJSON_AddStringToObject( d, "name", t_m->name );
  cJSON_AddStringToObject( d, "category", DRV_BUS_NONE == t_m->bus ? "custom" : "device" );
  copyIf( d, t_root, "summary" );
  copyIf( d, t_root, "info" );
  copyIf( d, t_root, "search" );
  copyIf( d, t_root, "expert" );
  jsonAdd( d, "driver", driverBlock( t_root, t_m ) );
  cJSON * inputs = t_m->isDisplay ? displayInputs( t_m ) : cJSON_Duplicate( jsonGet( t_root, "inputs" ), true );
  jsonAdd( d, "inputs", inputs ? inputs : cJSON_CreateArray() );
  cJSON * outputs = cJSON_Duplicate( jsonGet( t_root, "outputs" ), true );
  jsonAdd( d, "outputs", outputs ? outputs : cJSON_CreateArray() );
  cJSON * params = cJSON_Duplicate( jsonGet( t_root, "params" ), true );
  params         = params ? params : cJSON_CreateArray();
  addInstanceParams( params, t_m );
  if ( t_m->isDisplay ) {

    addDisplayParams( params, t_m );
  }
  jsonAdd( d, "params", params );
  jsonAdd( d, "resources", resources( t_m ) );
  if ( jsonGet( t_root, "dashboard" ) || t_m->isDisplay ) {

    cJSON * dash = jsonGet( t_root, "dashboard" ) ? cJSON_Duplicate( jsonGet( t_root, "dashboard" ), true ) : cJSON_CreateObject();
    if ( !jsonGet( dash, "widget" ) ) cJSON_AddStringToObject( dash, "widget", "display" );
    jsonAdd( d, "dashboard", dash );
  }
  return d;
}

void drvBuildDescriptor( drv_build_t * t_b ) {

  cJSON *     d = describe( t_b->root, t_b->m );
  node_desc_t desc;
  uint16_t    first = t_b->p->count, errors = t_b->p->errors;
  if ( !d ) {

    drvFail( t_b, "", 0, "out of memory" );
    return;
  }
  if ( descriptorParse( d, &desc, t_b->p ) ) {

    descriptorFree( &desc );
    t_b->m->descriptor = d;
    return;
  }
  // Descriptor problems carry paths such as /outputs/0/unit, which point at the same place in the driver file.
  for ( uint16_t k = first; k < t_b->p->count; ++k ) {

    strCopy( t_b->p->items[k].rule, sizeof t_b->p->items[k].rule, "driver" );
  }
  t_b->errors = (uint16_t)( t_b->errors + ( t_b->p->errors > errors ? t_b->p->errors - errors : 1 ) );
  cJSON_Delete( d );
}
