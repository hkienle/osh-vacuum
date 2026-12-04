// tool_pkg.c – caznic-tool driver check|test|build (M23 contract §2.14): code packages on the host with the device's
// loader and vector runner. check runs the manifest and module rules and the vectors on WAMR; test runs the vectors on
// the chosen back ends (native needs the package compiled in: CAZNIC_NATIVE_EXTRA); build spawns the SDK's CLI first.
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>

#include "base/codec.h"
#include "base/json.h"
#include "base/mem.h"
#include "driver/drv_codevec.h"
#include "driver/drv_load.h"
#include "driver/drv_native.h"
#include "driver/drv_vectors.h"
#include "tool.h"
#include "vm/drvvm.h"

extern char ** environ;

enum { kProblemCap = 64, kVectorCap = 32, kPathMax = 1024 };

typedef struct {
  char          dir[kPathMax];
  char          manifest[kPathMax];
  problems_t    problems;
  drv_model_t * m;
  uint8_t *     wasm;  // <dir>/<id>.wasm, NULL when missing
  size_t        wasmLen;
  char          sha256[kSha256Hex + 1];
} pkg_t;

static problem_t m_items[kProblemCap];

// <dir> or the path of its driver.json.
static void pkgPaths( pkg_t * t_p, const char * t_arg ) {

  size_t n = strlen( t_arg );
  if ( n > 5 && 0 == strcmp( t_arg + n - 5, ".json" ) ) {

    const char * slash = strrchr( t_arg, '/' );
    snprintf( t_p->manifest, sizeof t_p->manifest, "%s", t_arg );
    snprintf( t_p->dir, sizeof t_p->dir, "%.*s", slash ? (int)( slash - t_arg ) : 1, slash ? t_arg : "." );
  }
  else {

    snprintf( t_p->dir, sizeof t_p->dir, "%s", t_arg );
    snprintf( t_p->manifest, sizeof t_p->manifest, "%s/driver.json", t_arg );
  }
}

// Loads the manifest and the module next to it; false when the manifest is unreadable or invalid.
static bool pkgOpen( pkg_t * t_p, const char * t_arg ) {

  size_t len  = 0;
  char   path[kPathMax + 32];
  memset( t_p, 0, sizeof *t_p );
  problemsInit( &t_p->problems, m_items, kProblemCap );
  pkgPaths( t_p, t_arg );
  char * text = toolReadFile( t_p->manifest, &len );
  if ( !text ) {

    return false;
  }
  if ( ERR_OK != drvLoad( text, len, true, &t_p->m, &t_p->problems ) || !t_p->m ) {

    memFree( text );
    return false;
  }
  memFree( text );
  snprintf( path, sizeof path, "%s/%s.wasm", t_p->dir, t_p->m->id );
  FILE * f = t_p->m->isCode ? fopen( path, "rb" ) : NULL;
  if ( f ) {

    fclose( f );
    t_p->wasm = (uint8_t *)toolReadFile( path, &t_p->wasmLen );
    codecSha256Hex( t_p->wasm, t_p->wasmLen, t_p->sha256 );
  }
  return true;
}

static void pkgClose( pkg_t * t_p ) {

  drvModelFree( t_p->m );
  memFree( t_p->wasm );
  t_p->m    = NULL;
  t_p->wasm = NULL;
}

static void problemAt( pkg_t * t_p, const char * t_path, const char * t_msg ) {

  problemSetPath( problemsAdd( &t_p->problems, SEV_ERROR, "driver", "%s", t_msg ), t_path, 0 );
}

// The module rules a host can check: present, the manifest's hash, and on the VM that it loads.
static bool pkgModuleOk( pkg_t * t_p, bool t_onVm ) {

  char msg[kVmMsgMax + 64];
  if ( !t_p->wasm ) {

    snprintf( msg, sizeof msg, "%s.wasm is missing next to driver.json (run caznic-driver build)", t_p->m->id );
    problemAt( t_p, "/code", msg );
    return false;
  }
  if ( 0 != strcmp( t_p->sha256, t_p->m->sha256 ) ) {

    snprintf( msg, sizeof msg, "The module's SHA-256 is %.12s..., code.wasm_sha256 says %.12s...", t_p->sha256, t_p->m->sha256 );
    problemAt( t_p, "/code/wasm_sha256", msg );
    return false;
  }
  if ( t_onVm && !drvCodeVecCheckModule( t_p->wasm, t_p->wasmLen, msg, sizeof msg ) ) {

    problemAt( t_p, "/code", msg );
    return false;
  }
  return true;
}

static cJSON * useJson( const drv_codevec_t * t_o ) {

  cJSON * use = cJSON_CreateObject();
  for ( int fn = 0; fn < VM_FN_COUNT; ++fn ) {

    if ( t_o->ran[fn] ) {

      cJSON * one = cJSON_AddObjectToObject( use, vmFnName( (vm_fn_t)fn ) );
      cJSON_AddNumberToObject( one, "insns", t_o->use[fn].insns );
      cJSON_AddNumberToObject( one, "host_ms", t_o->use[fn].hostUs / 1000.0 );
    }
  }
  return use;
}

// The vectors on one back end as [{name, pass, msg?}]; the number of failures.
static int runVectors( pkg_t * t_p, drv_codevec_t * t_o, cJSON * t_tests ) {

  static drv_vector_result_t res[kVectorCap];
  int                        count  = 0;
  int                        failed = drvCodeVecRun( t_p->m, t_o, res, kVectorCap, &count );
  for ( int k = 0; k < count && k < kVectorCap; ++k ) {

    cJSON * v = cJSON_CreateObject();
    cJSON_AddStringToObject( v, "name", res[k].name );
    cJSON_AddBoolToObject( v, "pass", res[k].pass );
    if ( !res[k].pass ) {

      cJSON_AddStringToObject( v, "msg", res[k].msg );
    }
    cJSON_AddItemToArray( t_tests, v );
  }
  return failed;
}

static void printProblems( const pkg_t * t_p ) {

  for ( uint16_t k = 0; k < t_p->problems.count; ++k ) {

    const problem_t * p = &t_p->problems.items[k];
    printf( "  %s%s%.0d  %s\n", p->path[0] ? p->path : "/", p->col ? ":" : "", p->col, p->msg );
  }
}

static void printTests( const char * t_label, const cJSON * t_tests ) {

  const cJSON * it;
  int           n = 0, failed = 0;
  cJSON_ArrayForEach( it, t_tests ) {

    n++;
    if ( !cJSON_IsTrue( cJSON_GetObjectItemCaseSensitive( it, "pass" ) ) ) {

      failed++;
      printf( "  %s test \"%s\": %s\n", t_label, jsonStr( it, "name", "" ), jsonStr( it, "msg", "" ) );
    }
  }
  printf( "%s: %s (%d test vector%s)\n", t_label, failed ? "FAILED" : "ok", n, 1 == n ? "" : "s" );
}

static void printJson( cJSON * t_obj ) {

  char * text = cJSON_PrintUnformatted( t_obj );
  printf( "%s\n", text ? text : "{}" );
  memFree( text );
}

// ---------------------------------------------------------------- check

static int pkgCheck( const char * t_arg, bool t_json ) {

  pkg_t   p;
  cJSON * r     = cJSON_CreateObject();
  cJSON * tests = cJSON_CreateArray();
  bool    ok    = pkgOpen( &p, t_arg ) && p.m->isCode;
  if ( p.m && !p.m->isCode ) {

    problemAt( &p, "/code", "Not a code package (no code block); use check-driver for declarative drivers" );
  }
  if ( ok && !vmAvailable() ) {

    problemAt( &p, "/code", "This caznic-tool has no VM (built without WAMR): driver check needs it" );
    ok = false;
  }
  drv_codevec_t o = { .backend = DRV_CODE_WASM, .wasm = p.wasm, .wasmLen = p.wasmLen };
  ok              = ok && pkgModuleOk( &p, true );
  if ( ok && !drvCodeVecOpen( p.m, &o ) ) {

    problemAt( &p, "/code", o.loadMsg );
    ok = false;
  }
  ok = ok && 0 == runVectors( &p, &o, tests ) && 0 == p.problems.errors;
  cJSON_AddBoolToObject( r, "ok", ok );
  cJSON_AddItemToObject( r, "problems", jsonFromProblems( &p.problems ) );
  cJSON_AddItemToObject( r, "tests", tests );
  if ( p.m && p.m->isCode && p.wasm ) {

    cJSON * code    = cJSON_AddObjectToObject( r, "code" );
    cJSON * exports = cJSON_CreateArray();
    cJSON_AddNumberToObject( code, "bytes", (double)p.wasmLen );
    cJSON_AddStringToObject( code, "sha256", p.sha256 );
    for ( int fn = 0; fn < VM_FN_COUNT; ++fn ) {

      if ( o.exports & ( 1u << fn ) ) cJSON_AddItemToArray( exports, cJSON_CreateString( vmFnName( (vm_fn_t)fn ) ) );
    }
    cJSON_AddItemToObject( code, "exports", exports );
    cJSON_AddItemToObject( code, "use", useJson( &o ) );
  }
  if ( t_json ) {

    printJson( r );
  }
  else {

    printf( "%s: %s\n", t_arg, ok ? "ok" : "FAILED" );
    printProblems( &p );
    if ( cJSON_GetArraySize( tests ) ) printTests( "wasm", tests );
  }
  cJSON_Delete( r );
  pkgClose( &p );
  return ok ? kToolOk : kToolFailed;
}

// ---------------------------------------------------------------- test

// One back end: {tests, use}; false when a vector failed or the back end cannot run here.
static bool testOn( pkg_t * t_p, uint8_t t_backend, cJSON * t_backends, bool t_json ) {

  const char *  name = DRV_CODE_NATIVE == t_backend ? "native" : "wasm";
  drv_codevec_t o    = { .backend = t_backend, .wasm = t_p->wasm, .wasmLen = t_p->wasmLen };
  cJSON *       one  = cJSON_AddObjectToObject( t_backends, name );
  cJSON *       tests = cJSON_AddArrayToObject( one, "tests" );
  char          why[kPathMax + 96] = "";
  if ( DRV_CODE_NATIVE == t_backend && !drvNativeFind( t_p->m->id ) ) {

    snprintf( why, sizeof why, "not compiled in: configure with -DCAZNIC_NATIVE_EXTRA=%s", t_p->dir );
  }
  else if ( DRV_CODE_WASM == t_backend && !vmAvailable() ) {

    snprintf( why, sizeof why, "this caznic-tool has no VM (built without WAMR)" );
  }
  else if ( DRV_CODE_WASM == t_backend && !pkgModuleOk( t_p, true ) ) {

    snprintf( why, sizeof why, "%s", t_p->problems.items[t_p->problems.count - 1].msg );
  }
  if ( why[0] ) {

    cJSON_AddStringToObject( one, "error", why );
    if ( !t_json ) fprintf( stderr, "%s: %s\n", name, why );
    return false;
  }
  int failed = runVectors( t_p, &o, tests );
  cJSON_AddItemToObject( one, "use", useJson( &o ) );
  if ( !t_json ) printTests( name, tests );
  return 0 == failed;
}

// t_backend NULL: every back end this tool has for the package (the VM, the package compiled in).
static int pkgTest( const char * t_arg, const char * t_backend, bool t_json ) {

  pkg_t p;
  bool  any    = !t_backend;
  bool  wasm   = any || 0 == strcmp( t_backend, "wasm" ) || 0 == strcmp( t_backend, "both" );
  bool  native = any || 0 == strcmp( t_backend, "native" ) || 0 == strcmp( t_backend, "both" );
  if ( !wasm && !native ) {

    fprintf( stderr, "caznic-tool driver test: --backend must be wasm, native or both\n" );
    return kToolUsage;
  }
  if ( !pkgOpen( &p, t_arg ) || !p.m->isCode ) {

    if ( p.m ) problemAt( &p, "/code", "Not a code package (no code block); use check-driver for declarative drivers" );
    printf( "%s: FAILED\n", t_arg );
    printProblems( &p );
    pkgClose( &p );
    return kToolFailed;
  }
  if ( any ) {

    wasm   = vmAvailable();
    native = NULL != drvNativeFind( p.m->id );
    wasm   = wasm || !native;  // neither: wasm says why it cannot run
  }
  cJSON * r        = cJSON_CreateObject();
  cJSON * backends = cJSON_AddObjectToObject( r, "backends" );
  bool    ok       = true;
  if ( wasm ) ok = testOn( &p, DRV_CODE_WASM, backends, t_json ) && ok;
  if ( native ) ok = testOn( &p, DRV_CODE_NATIVE, backends, t_json ) && ok;
  if ( t_json ) printJson( r );
  cJSON_Delete( r );
  pkgClose( &p );
  return ok ? kToolOk : kToolFailed;
}

// ---------------------------------------------------------------- build

// Spawns `node sdk/bin/caznic-driver.mjs build <dir> [--bundle <file>]` (no shell); its exit code.
static int runBuild( const char * t_dir, const char * t_bundle ) {

  const char * root = getenv( "CAZNIC_ROOT" ) ? getenv( "CAZNIC_ROOT" ) : CAZNIC_ROOT;
  char         cli[kPathMax];
  char *       argv[7];
  int          n = 0;
  pid_t        pid;
  int          status = 0;
  snprintf( cli, sizeof cli, "%s/sdk/bin/caznic-driver.mjs", root );
  argv[n++] = "node";
  argv[n++] = cli;
  argv[n++] = "build";
  argv[n++] = (char *)t_dir;
  if ( t_bundle ) {

    argv[n++] = "--bundle";
    argv[n++] = (char *)t_bundle;
  }
  argv[n] = NULL;
  if ( 0 != posix_spawnp( &pid, "node", NULL, NULL, argv, environ ) ) {

    fprintf( stderr, "caznic-tool driver build: node could not be started\n" );
    return kToolFailed;
  }
  if ( waitpid( pid, &status, 0 ) < 0 || !WIFEXITED( status ) ) {

    return kToolFailed;
  }
  return WEXITSTATUS( status );
}

// ---------------------------------------------------------------- entry

static const char * takeValue( int * t_argc, char ** t_argv, const char * t_flag ) {

  for ( int k = 1; k + 1 < *t_argc; ++k ) {

    if ( 0 == strcmp( t_argv[k], t_flag ) ) {

      const char * v = t_argv[k + 1];
      memmove( &t_argv[k], &t_argv[k + 2], (size_t)( *t_argc - k - 1 ) * sizeof t_argv[0] );
      *t_argc -= 2;
      return v;
    }
  }
  return NULL;
}

static int usage( void ) {

  fprintf( stderr, "usage: caznic-tool driver check <dir> [--json]\n"
                   "       caznic-tool driver test <dir> [--backend wasm|native|both] [--json]\n"
                   "       caznic-tool driver build <dir> [--bundle <file>]\n" );
  return kToolUsage;
}

int toolPkg( int t_argc, char ** t_argv ) {

  bool         json    = toolTakeFlag( &t_argc, t_argv, "--json" );
  const char * backend = takeValue( &t_argc, t_argv, "--backend" );
  const char * bundle  = takeValue( &t_argc, t_argv, "--bundle" );
  if ( t_argc != 3 ) {

    return usage();
  }
  const char * sub = t_argv[1];
  const char * dir = t_argv[2];
  if ( 0 == strcmp( sub, "check" ) && !backend && !bundle ) {

    return pkgCheck( dir, json );
  }
  if ( 0 == strcmp( sub, "test" ) && !bundle ) {

    return pkgTest( dir, backend, json );
  }
  if ( 0 == strcmp( sub, "build" ) && !backend ) {

    int rc = runBuild( dir, bundle );
    return kToolOk == rc ? pkgCheck( dir, json ) : rc;
  }
  return usage();
}
