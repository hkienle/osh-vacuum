// tool_driver.c – caznic-tool check-driver: loads driver files with the device's loader (all checks of PLAN §5.4)
// and runs their test vectors with the real interpreter against the recorded bus transcript (§5.3.4).
#include <stdio.h>
#include <string.h>

#include "base/json.h"
#include "base/mem.h"
#include "driver/drv_load.h"
#include "driver/drv_vectors.h"
#include "tool.h"

enum { kProblemCap = 64, kVectorCap = 32 };

typedef struct {
  problems_t          list;
  drv_vector_result_t vectors[kVectorCap];
  int                 vectorCount;
  int                 vectorFails;
} drv_check_t;

static problem_t m_items[kProblemCap];

static void checkFile( const char * t_path, drv_check_t * t_out ) {

  size_t len  = 0;
  char * text = toolReadFile( t_path, &len );
  if ( !text ) {

    problemsAdd( &t_out->list, SEV_ERROR, "driver", "Cannot read the file" );
    return;
  }
  drv_model_t * m = NULL;
  if ( ERR_OK == drvLoad( text, len, true, &m, &t_out->list ) ) {

    t_out->vectorFails = drvVectorsRun( m, t_out->vectors, kVectorCap, &t_out->vectorCount );
  }
  drvModelFree( m );
  memFree( text );
}

static void printText( const char * t_file, const drv_check_t * t_c ) {

  const problems_t * l = &t_c->list;
  if ( 0 == l->errors && 0 == t_c->vectorFails ) {

    printf( "%s: ok (%d test vector%s)\n", t_file, t_c->vectorCount, 1 == t_c->vectorCount ? "" : "s" );
    return;
  }
  if ( l->errors ) {

    printf( "%s: %u error%s\n", t_file, l->errors, 1 == l->errors ? "" : "s" );
  }
  else {

    printf( "%s: %d of %d test vectors failed\n", t_file, t_c->vectorFails, t_c->vectorCount );
  }
  for ( uint16_t k = 0; k < l->count; ++k ) {

    const problem_t * p = &l->items[k];
    printf( "  %s%s%.0d  %s\n", p->path[0] ? p->path : "/", p->col ? ":" : "", p->col, p->msg );
  }
  for ( int k = 0; k < t_c->vectorCount && k < kVectorCap; ++k ) {

    if ( !t_c->vectors[k].pass ) {

      printf( "  test \"%s\": %s\n", t_c->vectors[k].name, t_c->vectors[k].msg );
    }
  }
}

static cJSON * toJson( const char * t_file, const drv_check_t * t_c ) {

  cJSON * item = cJSON_CreateObject();
  cJSON_AddStringToObject( item, "file", t_file );
  cJSON_AddBoolToObject( item, "ok", 0 == t_c->list.errors && 0 == t_c->vectorFails );
  cJSON_AddItemToObject( item, "problems", jsonFromProblems( &t_c->list ) );
  cJSON * vectors = cJSON_AddArrayToObject( item, "tests" );
  for ( int k = 0; k < t_c->vectorCount && k < kVectorCap; ++k ) {

    cJSON * v = cJSON_CreateObject();
    cJSON_AddStringToObject( v, "name", t_c->vectors[k].name );
    cJSON_AddBoolToObject( v, "pass", t_c->vectors[k].pass );
    if ( !t_c->vectors[k].pass ) {

      cJSON_AddStringToObject( v, "msg", t_c->vectors[k].msg );
    }
    cJSON_AddItemToArray( vectors, v );
  }
  return item;
}

int toolCheckDriver( int t_argc, char ** t_argv ) {

  bool asJson = toolTakeFlag( &t_argc, t_argv, "--json" );
  if ( t_argc < 2 ) {

    fprintf( stderr, "usage: caznic-tool check-driver [--json] <file>...\n" );
    return kToolUsage;
  }
  cJSON * report = cJSON_CreateArray();
  int     failed = 0;
  for ( int k = 1; k < t_argc; ++k ) {

    static drv_check_t c;
    memset( &c, 0, sizeof c );
    problemsInit( &c.list, m_items, kProblemCap );
    checkFile( t_argv[k], &c );
    failed += c.list.errors > 0 || c.vectorFails > 0;
    if ( asJson ) {

      cJSON_AddItemToArray( report, toJson( t_argv[k], &c ) );
    }
    else {

      printText( t_argv[k], &c );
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
