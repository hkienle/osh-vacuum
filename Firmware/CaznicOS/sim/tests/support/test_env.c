// test_env.c – Shared setup for the C test suites: base modules on the virtual clock, file and scratch helpers.
// Higher-level fixtures (a booted simulated device) live in sim_harness.c.
#include "test_env.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "base/events.h"
#include "base/json.h"
#include "base/log.h"
#include "base/mem.h"
#include "hal_host.h"
#include "vm/drvvm.h"

void testEnvBase( void ) {

  halHostReset( true );
  jsonInit();
  eventsInit();
  logInit();
}

char * testReadFile( const char * t_relPath, size_t * t_len ) {

  char path[1024];
  snprintf( path, sizeof path, "%s/%s", CAZNIC_ROOT, t_relPath );
  FILE * f = fopen( path, "rb" );
  if ( !f ) {

    char msg[1100];
    snprintf( msg, sizeof msg, "cannot open %s", path );
    TEST_FAIL_MESSAGE( msg );
  }
  fseek( f, 0, SEEK_END );
  long n = ftell( f );
  fseek( f, 0, SEEK_SET );
  char * buf = memAlloc( (size_t)n + 1, MEM_BIG );
  size_t got = fread( buf, 1, (size_t)n, f );
  fclose( f );
  buf[got] = 0;
  if ( t_len ) {

    *t_len = got;
  }
  return buf;
}

char * testDriverAs( const char * t_relPath, const char * t_version, char * t_was, size_t * t_len ) {

  size_t       len;
  char *       text = testReadFile( t_relPath, &len );
  const char * key  = "\"version\": \"";
  char *       at   = strstr( text, key );
  TEST_ASSERT_NOT_NULL_MESSAGE( at, "driver file without \"version\": \"" );
  at += strlen( key );
  char * end = strchr( at, '"' );
  TEST_ASSERT_TRUE( end && end - at < 16 );
  if ( t_was ) {

    snprintf( t_was, 16, "%.*s", (int)( end - at ), at );
  }
  char * out = text;
  if ( t_version ) {

    size_t cap = len + 32;
    out        = memAlloc( cap, MEM_BIG );
    len        = (size_t)snprintf( out, cap, "%.*s%s%s", (int)( at - text ), text, t_version, end );
    memFree( text );
  }
  if ( t_len ) {

    *t_len = len;
  }
  return out;
}

bool testCodeReady( const char * t_what ) {

  char         missing[512] = "";
  char         path[1024];
  const char * at = t_what ? t_what : "";
  if ( !vmAvailable() ) {

    snprintf( missing, sizeof missing, "no VM in this build" );
  }
  while ( !missing[0] && *at ) {

    size_t n = strcspn( at, " " );
    snprintf( path, sizeof path, "%s/%.*s", CAZNIC_ROOT, (int)n, at );
    FILE * f = n ? fopen( path, "rb" ) : NULL;
    if ( n && !f ) {

      snprintf( missing, sizeof missing, "missing %.*s", (int)n, at );
    }
    if ( f ) {

      fclose( f );
    }
    at += n + ( at[n] ? 1 : 0 );
  }
  if ( !missing[0] ) {

    return true;
  }
  const char * require = getenv( "CAZNIC_REQUIRE_CODE" );
  char         msg[600];
  snprintf( msg, sizeof msg, "needs wasm: %s", missing );
  if ( require && 0 == strcmp( require, "1" ) ) {

    TEST_FAIL_MESSAGE( msg );
  }
  TEST_IGNORE_MESSAGE( msg );
  return false;
}

const char * testScratchDir( const char * t_name ) {

  static char dir[512];
  char        cmd[600];
  snprintf( dir, sizeof dir, "scratch/%s", t_name );
  snprintf( cmd, sizeof cmd, "rm -rf '%s'", dir );
  if ( 0 != system( cmd ) ) {

    TEST_FAIL_MESSAGE( "cannot clear scratch directory" );
  }
  mkdir( "scratch", 0755 );
  mkdir( dir, 0755 );
  return dir;
}

void testAssertNum( double t_expected, double t_actual, double t_tol, int t_line ) {

  if ( isnan( t_expected ) && isnan( t_actual ) ) {

    return;
  }
  if ( isnan( t_expected ) != isnan( t_actual ) || fabs( t_expected - t_actual ) > t_tol ) {

    char msg[96];
    snprintf( msg, sizeof msg, "expected %.6g, got %.6g (tolerance %.3g)", t_expected, t_actual, t_tol );
    UNITY_TEST_FAIL( t_line, msg );
  }
}
