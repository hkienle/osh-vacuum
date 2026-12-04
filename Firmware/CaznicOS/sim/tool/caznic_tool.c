// caznic_tool.c – Entry point of caznic-tool: dispatches to the sub-commands and holds the shared start-up code.
// The tool runs the real core (loader, validator, catalog) on the host, so CI checks exactly what the device checks.
#include <stdio.h>
#include <string.h>

#include "base/events.h"
#include "base/json.h"
#include "base/log.h"
#include "base/mem.h"
#include "driver/drv_coderun.h"
#include "driver/drv_registry.h"
#include "driver/drv_work.h"
#include "embedded_assets.h"
#include "graph/catalog.h"
#include "graph/runtime.h"
#include "hal_host.h"
#include "nodes/nodes.h"
#include "services/i2cbus.h"
#include "services/kvstore.h"
#include "tool.h"
#include "vm/drvvm.h"

typedef struct {
  const char * name;
  tool_cmd_fn  fn;
  const char * usage;
} tool_cmd_t;

static const tool_cmd_t kCommands[] = {
  { "check-config", toolCheckConfig, "check-config [--json] <file>...  validate configurations like graph.load" },
  { "check-driver", toolCheckDriver, "check-driver [--json] <file>...  load driver files and run their test vectors" },
  { "driver", toolPkg, "driver check|test|build <dir> [--json] [--backend wasm|native|both] [--bundle <file>]  code packages" },
  { "catalog", toolCatalog, "catalog [--md]                    print the node catalog (JSON or Markdown)" },
  { "run", toolRun, "run [--tcp <port>] [--fs <dir>] [--fast]  run the simulated device on stdin/stdout or TCP" },
};

static void printUsage( void ) {

  fprintf( stderr, "usage: caznic-tool <command> [options]\n\ncommands:\n" );
  for ( size_t k = 0; k < sizeof kCommands / sizeof kCommands[0]; ++k ) {

    fprintf( stderr, "  %s\n", kCommands[k].usage );
  }
}

bool toolInit( void ) {

  problem_t  items[8];
  problems_t problems;
  problemsInit( &problems, items, 8 );
  halHostReset( true );
  jsonInit();
  eventsInit();
  logInit();
  catalogInit();
  if ( 0 != nodesRegister( &problems ) ) {

    for ( uint16_t k = 0; k < problems.count; ++k ) {

      fprintf( stderr, "built-in node type: %s %s\n", items[k].path, items[k].msg );
    }
    return false;
  }
  runtimeInit();
  i2cbusInit();
  vmInit();
  drvWorkInit( false, false );  // code jobs run inline in the tool
  kvstoreInit();
  drvRegistryInit();
  problemsInit( &problems, items, 8 );
  if ( 0 != drvRegistryLoadBundled( g_embeddedDrivers, g_embeddedDriverCount, &problems ) ) {

    for ( uint16_t k = 0; k < problems.count; ++k ) {

      fprintf( stderr, "bundled driver: %s:%d %s\n", items[k].path, items[k].col, items[k].msg );
    }
  }
  problemsInit( &problems, items, 8 );
  if ( 0 != drvRegistryLoadNative( &problems ) ) {  // the bundled code packages, as the device registers them

    for ( uint16_t k = 0; k < problems.count; ++k ) {

      fprintf( stderr, "bundled code package: %s:%d %s\n", items[k].path, items[k].col, items[k].msg );
    }
  }
  return true;
}

void toolShutdown( void ) {

  runtimeShutdown();
  codeModReset();
  kvstoreInit();
  vmShutdown();
  catalogShutdown();
}

char * toolReadFile( const char * t_path, size_t * t_len ) {

  FILE * f = fopen( t_path, "rb" );
  if ( !f ) {

    fprintf( stderr, "%s: cannot open\n", t_path );
    return NULL;
  }
  fseek( f, 0, SEEK_END );
  long n = ftell( f );
  fseek( f, 0, SEEK_SET );
  char * buf = n >= 0 ? memAlloc( (size_t)n + 1, MEM_BIG ) : NULL;
  size_t got = buf ? fread( buf, 1, (size_t)n, f ) : 0;
  fclose( f );
  if ( !buf ) {

    fprintf( stderr, "%s: cannot read\n", t_path );
    return NULL;
  }
  buf[got] = 0;
  *t_len   = got;
  return buf;
}

bool toolTakeFlag( int * t_argc, char ** t_argv, const char * t_flag ) {

  for ( int k = 1; k < *t_argc; ++k ) {

    if ( 0 == strcmp( t_argv[k], t_flag ) ) {

      memmove( &t_argv[k], &t_argv[k + 1], (size_t)( *t_argc - k ) * sizeof t_argv[0] );
      ( *t_argc )--;
      return true;
    }
  }
  return false;
}

int main( int t_argc, char ** t_argv ) {

  if ( t_argc < 2 || 0 == strcmp( t_argv[1], "--help" ) || 0 == strcmp( t_argv[1], "-h" ) ) {

    printUsage();
    return t_argc < 2 ? kToolUsage : kToolOk;
  }
  for ( size_t k = 0; k < sizeof kCommands / sizeof kCommands[0]; ++k ) {

    if ( 0 == strcmp( t_argv[1], kCommands[k].name ) ) {

      if ( !toolInit() ) {

        return kToolFailed;
      }
      int rc = kCommands[k].fn( t_argc - 1, t_argv + 1 );
      toolShutdown();
      return rc;
    }
  }
  fprintf( stderr, "caznic-tool: unknown command \"%s\"\n\n", t_argv[1] );
  printUsage();
  return kToolUsage;
}
