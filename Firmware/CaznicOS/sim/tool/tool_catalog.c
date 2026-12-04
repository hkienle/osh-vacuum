// tool_catalog.c – caznic-tool catalog: prints the node catalog exactly as catalog.get delivers it (JSON array of
// descriptors), or as the Markdown reference docs/NODES.md (--md). tools/gen-catalog.mjs writes both into the repo.
#include <stdio.h>
#include <string.h>

#include "base/json.h"
#include "base/mem.h"
#include "graph/catalog.h"
#include "graph/descriptor.h"
#include "tool.h"

static const char * const kCategoryTitles[][2] = {
  { "input", "Inputs" },   { "output", "Outputs" }, { "device", "Devices" },  { "logic", "Logic" },
  { "math", "Math" },      { "time", "Time" },      { "color_text", "Color & Text" }, { "constant", "Constants" },
};

// ---------------------------------------------------------------- Markdown helpers

static const cJSON * get( const cJSON * t_obj, const char * t_key ) { return cJSON_GetObjectItemCaseSensitive( t_obj, t_key ); }

// Prints text for a table cell: pipes escaped, line breaks as spaces.
static void cell( const char * t_text ) {

  for ( const char * c = t_text; *c; ++c ) {

    if ( '|' == *c ) {

      fputs( "\\|", stdout );
    }
    else {

      putchar( '\n' == *c ? ' ' : *c );
    }
  }
}

// Prints a JSON value in backticks (`100`, `"ON"`, `[30,60,100]`), or "–" if absent.
static void value( const cJSON * t_v ) {

  if ( !t_v ) {

    fputs( "–", stdout );
    return;
  }
  char * text = cJSON_PrintUnformatted( t_v );
  fputs( "`", stdout );
  cell( text );
  fputs( "`", stdout );
  memFree( text );
}

// Appends "; " between the parts of a notes cell.
static void sep( bool * t_first ) {

  if ( !*t_first ) {

    fputs( "; ", stdout );
  }
  *t_first = false;
}

// ---------------------------------------------------------------- ports

static void portNotes( const cJSON * t_port ) {

  bool          first = true;
  const cJSON * range = get( t_port, "range" );
  if ( cJSON_GetArraySize( range ) == 2 ) {

    sep( &first );
    printf( "range %g…%g", cJSON_GetArrayItem( range, 0 )->valuedouble, cJSON_GetArrayItem( range, 1 )->valuedouble );
  }
  if ( get( t_port, "decimals" ) ) {

    sep( &first );
    printf( "%d decimals", (int)jsonNum( t_port, "decimals", 0 ) );
  }
  if ( jsonBool( t_port, "pulse", false ) ) {

    sep( &first );
    fputs( "pulse", stdout );
  }
  if ( get( t_port, "group" ) ) {

    sep( &first );
    fputs( "collecting input ", stdout );
    cell( jsonStr( t_port, "group", "" ) );
  }
  if ( get( t_port, "info" ) ) {

    sep( &first );
    cell( jsonStr( t_port, "info", "" ) );
  }
}

static void portRow( const cJSON * t_port, bool t_input ) {

  printf( "| `%s` | ", jsonStr( t_port, "id", "" ) );
  cell( jsonStr( t_port, "name", "" ) );
  printf( " | %s", jsonStr( t_port, "type", "" ) );
  if ( get( t_port, "unit" ) ) {

    printf( " (%s)", jsonStr( t_port, "unit", "" ) );
  }
  if ( t_input ) {

    fputs( " | ", stdout );
    if ( get( t_port, "param" ) ) {

      printf( "parameter `%s`", jsonStr( t_port, "param", "" ) );
    }
    else {

      value( get( t_port, "default" ) );
    }
  }
  fputs( " | ", stdout );
  portNotes( t_port );
  fputs( " |\n", stdout );
}

static void portTable( const cJSON * t_ports, bool t_input ) {

  if ( 0 == cJSON_GetArraySize( t_ports ) ) {

    return;
  }
  puts( t_input ? "| Input | Name | Type | Default | Notes |\n|---|---|---|---|---|"
                : "| Output | Name | Type | Notes |\n|---|---|---|---|" );
  const cJSON * it;
  cJSON_ArrayForEach( it, t_ports ) { portRow( it, t_input ); }
  putchar( '\n' );
}

// ---------------------------------------------------------------- parameters

static void paramLimits( const cJSON * t_p ) {

  const cJSON * opts = get( t_p, "options" );
  if ( opts ) {

    const cJSON * it;
    cJSON_ArrayForEach( it, opts ) {

      fputs( it == opts->child ? "" : ", ", stdout );
      value( get( it, "v" ) );
      if ( 0 != strcmp( jsonStr( it, "label", "" ), cJSON_IsString( get( it, "v" ) ) ? get( it, "v" )->valuestring : "" ) ) {

        fputs( " ", stdout );
        cell( jsonStr( it, "label", "" ) );
      }
    }
    return;
  }
  if ( get( t_p, "min" ) && get( t_p, "max" ) ) {

    printf( "%g…%g", jsonNum( t_p, "min", 0 ), jsonNum( t_p, "max", 0 ) );
  }
  else if ( get( t_p, "min" ) || get( t_p, "max" ) ) {

    printf( get( t_p, "min" ) ? "≥ %g" : "≤ %g", jsonNum( t_p, "min", jsonNum( t_p, "max", 0 ) ) );
  }
  if ( get( t_p, "step" ) ) {

    printf( " step %g", jsonNum( t_p, "step", 1 ) );
  }
  if ( get( t_p, "unit" ) ) {

    printf( " %s", jsonStr( t_p, "unit", "" ) );
  }
  if ( get( t_p, "max_len" ) ) {

    printf( "≤ %d characters", (int)jsonNum( t_p, "max_len", 0 ) );
  }
}

static void paramNotes( const cJSON * t_p ) {

  static const char * const kFlags[][2] = {
    { "setting", "pinned to Settings" }, { "hardware", "My vacuum (hardware profile)" }, { "expert", "Expert mode" },
    { "rebuild", "restarts the node" },  { "live", "live" },
  };
  bool first = true;
  for ( size_t k = 0; k < sizeof kFlags / sizeof kFlags[0]; ++k ) {

    if ( jsonBool( t_p, kFlags[k][0], false ) ) {

      sep( &first );
      fputs( kFlags[k][1], stdout );
    }
  }
  const cJSON * showIf = get( t_p, "show_if" );
  if ( showIf ) {

    sep( &first );
    printf( "shown if `%s` = ", jsonStr( showIf, "param", "" ) );
    value( get( showIf, "is" ) );
  }
  if ( get( t_p, "info" ) ) {

    sep( &first );
    cell( jsonStr( t_p, "info", "" ) );
  }
}

static void paramTable( const cJSON * t_params ) {

  if ( 0 == cJSON_GetArraySize( t_params ) ) {

    return;
  }
  puts( "| Parameter | Name | Type | Default | Range / options | Notes |\n|---|---|---|---|---|---|" );
  const cJSON * it;
  cJSON_ArrayForEach( it, t_params ) {

    printf( "| `%s` | ", jsonStr( it, "id", "" ) );
    cell( jsonStr( it, "name", "" ) );
    printf( " | %s | ", jsonStr( it, "type", "" ) );
    value( get( it, "default" ) );
    fputs( " | ", stdout );
    paramLimits( it );
    fputs( " | ", stdout );
    paramNotes( it );
    fputs( " |\n", stdout );
  }
  putchar( '\n' );
}

// ---------------------------------------------------------------- node types

static void driverLine( const cJSON * t_drv ) {

  const cJSON * i2c  = get( t_drv, "i2c" );
  const cJSON * spi  = get( t_drv, "spi" );
  const cJSON * uart = get( t_drv, "uart" );
  printf( "Driver `%s` %s (%s", jsonStr( t_drv, "id", "" ), jsonStr( t_drv, "version", "" ), jsonStr( t_drv, "kind", "" ) );
  if ( get( t_drv, "vendor" ) ) {

    printf( ", %s", jsonStr( t_drv, "vendor", "" ) );
  }
  if ( spi ) {

    printf( "), SPI on J40 at %g MHz, mode %g, %s, about %g mA.\n\n", jsonNum( spi, "hz", 0 ) / 1e6, jsonNum( spi, "mode", 0 ),
            get( spi, "dc" ) ? "D/C on IO2" : "chip select IO10 or IO2", jsonNum( spi, "current_ma", 0 ) );
  }
  else if ( uart ) {

    printf( "), UART on J40 at %g baud %s%s, about %g mA.\n\n", jsonNum( uart, "baud", 0 ), jsonStr( uart, "format", "8N1" ),
            cJSON_IsTrue( get( uart, "rs485" ) ) ? " (RS-485)" : "", jsonNum( uart, "current_ma", 0 ) );
  }
  else {

    char * addr = cJSON_PrintUnformatted( get( i2c, "addr" ) );
    printf( "), I2C %s, about %g mA.\n\n", addr ? addr : "[]", jsonNum( i2c, "current_ma", 0 ) );
    memFree( addr );
  }
}

static void resourcesLine( const cJSON * t_res ) {

  if ( 0 == cJSON_GetArraySize( t_res ) ) {

    return;
  }
  fputs( "Resources:", stdout );
  const cJSON * it;
  cJSON_ArrayForEach( it, t_res ) { printf( " `%s`", it->valuestring ); }
  fputs( "\n\n", stdout );
}

static void nodeSection( const cJSON * t_d ) {

  printf( "### %s · `%s`\n\n", jsonStr( t_d, "name", "" ), jsonStr( t_d, "type", "" ) );
  printf( "%s%s\n\n", jsonStr( t_d, "summary", "" ), jsonBool( t_d, "expert", false ) ? " *(Expert mode)*" : "" );
  if ( get( t_d, "info" ) ) {

    printf( "%s\n\n", jsonStr( t_d, "info", "" ) );
  }
  if ( get( t_d, "driver" ) ) {

    driverLine( get( t_d, "driver" ) );
  }
  portTable( get( t_d, "inputs" ), true );
  portTable( get( t_d, "outputs" ), false );
  paramTable( get( t_d, "params" ) );
  resourcesLine( get( t_d, "resources" ) );
}

static int countCategory( const cJSON * t_cat, const char * t_category ) {

  int           n = 0;
  const cJSON * it;
  cJSON_ArrayForEach( it, t_cat ) { n += 0 == strcmp( jsonStr( it, "category", "" ), t_category ); }
  return n;
}

static void printMarkdown( const cJSON * t_cat ) {

  puts( "# CaznicOS node catalog\n" );
  puts( "<!-- Generated by `caznic-tool catalog --md` (tools/gen-catalog.mjs). Do not edit by hand. -->\n" );
  printf( "%d node types, catalog hash `%08x`. Ports and parameters as the app shows them; the behaviour of each type is\n"
          "described in docs/PLAN.md §4.5 and, for drivers, in the driver file.\n\n",
          cJSON_GetArraySize( t_cat ), (unsigned)catalogHash() );
  for ( size_t c = 0; c < sizeof kCategoryTitles / sizeof kCategoryTitles[0]; ++c ) {

    if ( 0 == countCategory( t_cat, kCategoryTitles[c][0] ) ) {

      continue;
    }
    printf( "## %s\n\n", kCategoryTitles[c][1] );
    const cJSON * it;
    cJSON_ArrayForEach( it, t_cat ) {

      if ( 0 == strcmp( jsonStr( it, "category", "" ), kCategoryTitles[c][0] ) ) {

        nodeSection( it );
      }
    }
  }
}

int toolCatalog( int t_argc, char ** t_argv ) {

  bool md = toolTakeFlag( &t_argc, t_argv, "--md" );
  if ( t_argc > 1 ) {

    fprintf( stderr, "usage: caznic-tool catalog [--md]\n" );
    return kToolUsage;
  }
  cJSON * cat = catalogJson();
  if ( md ) {

    printMarkdown( cat );
  }
  else {

    char * text = cJSON_PrintUnformatted( cat );
    printf( "%s\n", text );
    memFree( text );
  }
  cJSON_Delete( cat );
  return kToolOk;
}
