// drv_desc.c – Node type descriptor of a driver (PLAN §4.5 "Qwiic devices", §5.4 step 7): the driver's ports and
// parameters plus the instance parameters addr, mux_ch (and text_size for displays), the standard display inputs,
// the `driver` block and the I2C resources. Checked with the same rules as native descriptors.
#include <stdio.h>
#include <string.h>

#include "base/json.h"
#include "driver/drv_build.h"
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
  if ( t_m->isDisplay ) {

    cJSON * size = param( t_params, "text_size", "Text size", "enum", "Large text shows fewer characters per line." );
    opts         = cJSON_AddArrayToObject( size, "options" );
    option( opts, cJSON_CreateNumber( 1 ), "Small" );
    option( opts, cJSON_CreateNumber( 2 ), "Large" );
    cJSON_AddNumberToObject( size, "default", 1 );
  }
}

static cJSON * port( cJSON * t_list, const char * t_id, const char * t_name, const char * t_type ) {

  cJSON * p = cJSON_CreateObject();
  cJSON_AddStringToObject( p, "id", t_id );
  cJSON_AddStringToObject( p, "name", t_name );
  cJSON_AddStringToObject( p, "type", t_type );
  return jsonPush( t_list, p ) ? p : NULL;
}

static cJSON * displayInputs( void ) {

  cJSON * list = cJSON_CreateArray();
  for ( int k = 1; k <= 4; ++k ) {

    char id[8], name[8];
    snprintf( id, sizeof id, "line%d", k );
    snprintf( name, sizeof name, "Line %d", k );
    port( list, id, name, "text" );
  }
  cJSON * bar = port( list, "bar", "Bar", "num" );
  cJSON_AddStringToObject( bar, "unit", "%" );
  jsonAdd( bar, "range", cJSON_CreateIntArray( ( const int[] ){ 0, 100 }, 2 ) );
  cJSON_AddStringToObject( bar, "info", "Draws a bar along the bottom edge while connected." );
  cJSON * on = port( list, "on", "On", "bool" );
  cJSON_AddBoolToObject( on, "default", true );
  return list;
}

static cJSON * driverBlock( const cJSON * t_root, const drv_model_t * t_m ) {

  cJSON * d   = cJSON_CreateObject();
  cJSON * i2c = cJSON_Duplicate( jsonGet( t_root, "i2c" ), true );
  cJSON_DeleteItemFromObjectCaseSensitive( i2c, "speed" );
  cJSON_AddStringToObject( d, "id", t_m->id );
  cJSON_AddStringToObject( d, "version", t_m->version );
  cJSON_AddStringToObject( d, "kind", t_m->kind );
  copyIf( d, t_root, "vendor" );
  copyIf( d, t_root, "links" );
  jsonAdd( d, "i2c", i2c );
  if ( t_m->isDisplay ) {

    cJSON * disp = cJSON_AddObjectToObject( d, "display" );
    cJSON_AddNumberToObject( disp, "width", t_m->display.width );
    cJSON_AddNumberToObject( disp, "height", t_m->display.height );
  }
  return d;
}

static cJSON * resources( const drv_model_t * t_m ) {

  cJSON * list = cJSON_CreateArray();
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
  cJSON_AddStringToObject( d, "category", "device" );
  copyIf( d, t_root, "summary" );
  copyIf( d, t_root, "info" );
  copyIf( d, t_root, "expert" );
  jsonAdd( d, "driver", driverBlock( t_root, t_m ) );
  cJSON * inputs = t_m->isDisplay ? displayInputs() : cJSON_Duplicate( jsonGet( t_root, "inputs" ), true );
  jsonAdd( d, "inputs", inputs ? inputs : cJSON_CreateArray() );
  cJSON * outputs = cJSON_Duplicate( jsonGet( t_root, "outputs" ), true );
  jsonAdd( d, "outputs", outputs ? outputs : cJSON_CreateArray() );
  cJSON * params = cJSON_Duplicate( jsonGet( t_root, "params" ), true );
  params         = params ? params : cJSON_CreateArray();
  addInstanceParams( params, t_m );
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
