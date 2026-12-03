// tool_check.c – caznic-tool check-config: runs the device's configuration parser and validator (PLAN §4.6) over
// files and prints the problems, as text for people or as JSON for scripts (tools/check-drivers.mjs, CI).
#include <stdio.h>
#include <string.h>

#include "base/json.h"
#include "base/mem.h"
#include "graph/config.h"
#include "graph/validate.h"
#include "tool.h"

enum { kProblemCap = 128 };

static problem_t m_items[kProblemCap];

// Prints one problem as "  error   fan_in       m.a      Input …".
static void printProblem( const problem_t * t_p ) {

  char where[64];
  snprintf( where, sizeof where, "%s%s%s%s%s", t_p->node, t_p->port[0] ? "." : "", t_p->port,
            t_p->param[0] ? ":" : "", t_p->param );
  if ( t_p->path[0] ) {

    snprintf( where, sizeof where, "%s", t_p->path );
  }
  printf( "  %-7s %-15s %-20s %s\n", SEV_WARNING == t_p->severity ? "warning" : "error", t_p->rule, where, t_p->msg );
}

static void printText( const char * t_file, const problems_t * t_list ) {

  if ( 0 == t_list->count ) {

    printf( "%s: ok\n", t_file );
    return;
  }
  printf( "%s: %u error%s, %u warning%s\n", t_file, t_list->errors, 1 == t_list->errors ? "" : "s", t_list->warnings,
          1 == t_list->warnings ? "" : "s" );
  for ( uint16_t k = 0; k < t_list->count; ++k ) {

    printProblem( &t_list->items[k] );
  }
  if ( t_list->dropped ) {

    printf( "  … %u more\n", t_list->dropped );
  }
}

// Parses and validates one file into t_list. A missing file counts as a format error.
static void checkFile( const char * t_path, problems_t * t_list ) {

  size_t len  = 0;
  char * text = toolReadFile( t_path, &len );
  if ( !text ) {

    problemsAdd( t_list, SEV_ERROR, "format", "Cannot read the file" );
    return;
  }
  config_t * cfg = configParse( text, len, t_list );
  if ( cfg ) {

    validateConfig( cfg, t_list );
  }
  configFree( cfg );
  memFree( text );
}

int toolCheckConfig( int t_argc, char ** t_argv ) {

  bool asJson = toolTakeFlag( &t_argc, t_argv, "--json" );
  if ( t_argc < 2 ) {

    fprintf( stderr, "usage: caznic-tool check-config [--json] <file>...\n" );
    return kToolUsage;
  }
  cJSON * report = cJSON_CreateArray();
  int     failed = 0;
  for ( int k = 1; k < t_argc; ++k ) {

    problems_t list;
    problemsInit( &list, m_items, kProblemCap );
    checkFile( t_argv[k], &list );
    failed += list.errors > 0;
    if ( asJson ) {

      cJSON * item = cJSON_CreateObject();
      cJSON_AddStringToObject( item, "file", t_argv[k] );
      cJSON_AddBoolToObject( item, "ok", 0 == list.errors );
      cJSON_AddItemToObject( item, "problems", jsonFromProblems( &list ) );
      cJSON_AddItemToArray( report, item );
    }
    else {

      printText( t_argv[k], &list );
    }
  }
  if ( asJson ) {

    char * text = cJSON_PrintUnformatted( report );
    printf( "%s\n", text );
    memFree( text );
  }
  cJSON_Delete( report );
  return failed ? kToolFailed : kToolOk;
}
