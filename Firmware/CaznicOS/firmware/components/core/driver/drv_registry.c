// drv_registry.c – Records of known drivers and their catalog entries. A registered model is owned by its catalog
// entry (freed with it), so a running graph keeps a replaced version alive until it is swapped out.
#include "driver/drv_registry.h"

#include <stdio.h>
#include <string.h>

#include "base/codec.h"
#include "base/log.h"
#include "base/mem.h"
#include "caznic/limits.h"
#include "driver/drv_code.h"
#include "driver/drv_codevec.h"
#include "driver/drv_load.h"
#include "driver/drv_native.h"
#include "driver/drv_node.h"
#include "driver/drv_vectors.h"
#include "graph/catalog.h"
#include "services/storage.h"
#include "vm/drvvm.h"

enum { kMaxRecords = kMaxInstalledDrivers + 24 };

static drv_record_t m_records[kMaxRecords];
static size_t       m_count;

static void freeModel( void * t_model ) { drvModelFree( t_model ); }

static drv_record_t * findRecord( const char * t_id ) {

  for ( size_t k = 0; k < m_count; ++k ) {

    if ( 0 == strcmp( m_records[k].id, t_id ) ) {

      return &m_records[k];
    }
  }
  return NULL;
}

static void typeName( const char * t_id, char * t_out, size_t t_size ) { snprintf( t_out, t_size, "drv:%s", t_id ); }

// Hands a loaded model to the catalog as `drv:<id>` (replacing a registered version). Code packages get their own
// adapter (M23).
static err_t enter( drv_model_t * t_m, problems_t * t_problems ) {

  char             type[kTypeMax + 1];
  catalog_driver_t drv = { .type = type, .rev = 1, .vt = t_m->isCode ? &g_drvCodeNodeType : &g_drvNodeType,
                           .descriptor = t_m->descriptor,
                           .stateSize = t_m->isCode ? drvCodeStateSize( t_m ) : drvNodeStateSize( t_m ), .model = t_m,
                           .freeModel = freeModel, .busMaxHz = t_m->speedHz, .busMinHz = t_m->minBusHz };
  typeName( t_m->id, type, sizeof type );
  t_m->descriptor = NULL;  // ownership passes to the catalog
  return catalogAddDriver( &drv, t_problems );
}

// Enters the model in the catalog first; only a driver the catalog accepted gets (or updates) its record. The caller
// made sure a new id has room. t_bundled (may be NULL) is the bundled file the model came from.
static err_t registerModel( drv_model_t * t_m, drv_source_t t_src, const core_file_t * t_bundled, problems_t * t_problems ) {

  drv_record_t rec;
  memset( &rec, 0, sizeof rec );
  strCopy( rec.id, sizeof rec.id, t_m->id );
  strCopy( rec.version, sizeof rec.version, t_m->version );
  strCopy( rec.name, sizeof rec.name, t_m->name );
  strCopy( rec.kind, sizeof rec.kind, t_m->kind );
  rec.source = (uint8_t)t_src;
  rec.code   = t_m->isCode ? t_m->backend : DRV_CODE_NONE;
  rec.bytes  = t_m->isCode ? t_m->wasmBytes : 0;
  err_t err  = enter( t_m, t_problems );  // the model belongs to the catalog from here on (freed on failure)
  if ( ERR_OK != err ) {

    return err;
  }
  drv_record_t * r = findRecord( rec.id );
  if ( !r ) {

    r  = &m_records[m_count++];
    *r = rec;
  }
  strCopy( r->version, sizeof r->version, rec.version );
  strCopy( r->name, sizeof r->name, rec.name );
  strCopy( r->kind, sizeof r->kind, rec.kind );
  r->source = rec.source;
  r->code   = rec.code;
  r->bytes  = rec.bytes;
  if ( t_bundled ) {

    r->bundledText = t_bundled->text;
    r->bundledLen  = t_bundled->len;
    strCopy( r->bundledVersion, sizeof r->bundledVersion, rec.version );
  }
  return ERR_OK;
}

void drvRegistryInit( void ) {

  memset( m_records, 0, sizeof m_records );
  m_count = 0;
}

int drvRegistryLoadBundled( const core_file_t * t_files, size_t t_count, problems_t * t_problems ) {

  int failures = 0;
  for ( size_t k = 0; k < t_count; ++k ) {

    drv_model_t * m   = NULL;
    err_t         err = drvLoad( t_files[k].text, t_files[k].len, false, &m, t_problems );
    if ( ERR_OK == err && m_count >= kMaxRecords ) {

      err = ERR_TOO_LARGE;
    }
    if ( ERR_OK == err ) {

      err = registerModel( m, DRV_SRC_BUNDLED, &t_files[k], t_problems );
    }
    else {

      drvModelFree( m );
    }
    if ( ERR_OK != err ) {

      logWrite( HAL_LOG_ERROR, "bundled driver %s: %s", t_files[k].name, errName( err ) );
      failures++;
    }
  }
  return failures;
}

int drvRegistryLoadNative( problems_t * t_problems ) {

  int failures = 0;
  for ( size_t k = 0; k < g_drvNativePkgCount; ++k ) {

    const drv_native_pkg_t * p   = &g_drvNativePkgs[k];
    core_file_t              f   = { .name = p->id, .text = p->manifest, .len = p->manifestLen };
    drv_model_t *            m   = NULL;
    err_t                    err = ERR_OK;
    if ( p->extra ) {

      continue;  // compiled in for tests and tools only
    }
    err = drvLoad( p->manifest, p->manifestLen, false, &m, t_problems );
    err = ERR_OK == err && ( !m->isCode || m_count >= kMaxRecords ) ? ERR_INVALID_DRIVER : err;
    if ( ERR_OK == err ) {

      drvModelSetBackend( m, DRV_CODE_NATIVE, 0 );
      err = registerModel( m, DRV_SRC_BUNDLED, &f, t_problems );
    }
    else {

      drvModelFree( m );
    }
    if ( ERR_OK != err ) {

      logWrite( HAL_LOG_ERROR, "bundled code package %s: %s", p->id, errName( err ) );
      failures++;
    }
  }
  return failures;
}

uint8_t drvRegistryBackend( const char * t_id, bool t_bundled ) {

  const drv_native_pkg_t * p = drvNativeFind( t_id );
  if ( t_bundled ) {

    return p && !p->extra ? DRV_CODE_NATIVE : DRV_CODE_NONE;
  }
  if ( vmAvailable() ) {

    return DRV_CODE_WASM;
  }
  return p ? DRV_CODE_NATIVE : DRV_CODE_NONE;
}

// An actuator is installed only if its test vectors pass, the "safe" transcripts among them (proposal §2.5): the
// bytes that hold it are proven before it can move anything. Other drivers keep no tests. A code package's vectors
// run on the back end it got, with the module that came with it.
static err_t prove( drv_model_t * t_m, const uint8_t * t_wasm, size_t t_wasmLen, problems_t * t_problems ) {

  drv_vector_result_t res;
  drv_codevec_t       o = { .backend = t_m->backend, .wasm = t_wasm, .wasmLen = t_wasmLen };
  int k = !t_m->actuator ? -1 : t_m->isCode ? drvCodeVecFirstFailure( t_m, &o, &res ) : drvVectorsFirstFailure( t_m, &res );
  cJSON_Delete( t_m->tests );
  t_m->tests = NULL;
  if ( k < 0 ) {

    return ERR_OK;
  }
  char path[24];
  snprintf( path, sizeof path, "/tests/%d", k );
  problemSetPath( problemsAdd( t_problems, SEV_ERROR, "driver", "Test \"%s\" fails: %s (an actuator is installed only when its tests pass)", res.name, res.msg ), path, 0 );
  return ERR_INVALID_DRIVER;
}

// Chooses a code package's back end and checks its module: the hash it must have, and on the VM that it loads.
static err_t codeBackend( drv_model_t * t_m, const uint8_t * t_wasm, size_t t_wasmLen, problems_t * t_problems ) {

  char    hex[kSha256Hex + 1];
  char    msg[kVmMsgMax];
  size_t  bytes   = t_wasmLen;
  uint8_t backend = drvRegistryBackend( t_m->id, false );
  if ( DRV_CODE_NONE == backend ) {

    return ERR_UNSUPPORTED;
  }
  if ( t_wasm ) {

    codecSha256Hex( t_wasm, t_wasmLen, hex );
    if ( 0 != strcmp( hex, t_m->sha256 ) ) {

      problemSetPath( problemsAdd( t_problems, SEV_ERROR, "driver", "The module's SHA-256 is %.12s..., not code.wasm_sha256", hex ),
                      "/code/wasm_sha256", 0 );
      return ERR_INVALID_DRIVER;
    }
  }
  if ( DRV_CODE_WASM == backend && t_wasm && !drvCodeVecCheckModule( t_wasm, t_wasmLen, msg, sizeof msg ) ) {

    problemSetPath( problemsAdd( t_problems, SEV_ERROR, "driver", "%s", msg ), "/code", 0 );
    return ERR_INVALID_DRIVER;
  }
  if ( DRV_CODE_WASM == backend && !t_wasm && ERR_OK != storageSizeBin( kStorageDrvDir, t_m->id, ".wasm", &bytes ) ) {

    problemSetPath( problemsAdd( t_problems, SEV_ERROR, "driver", "/drv/%s.wasm is missing", t_m->id ), "/code", 0 );
    return ERR_INVALID_DRIVER;
  }
  drvModelSetBackend( t_m, backend, DRV_CODE_WASM == backend ? (uint32_t)bytes : 0 );
  return ERR_OK;
}

err_t drvRegistryInstall( const char * t_text, size_t t_len, bool t_force, drv_install_t * t_out, problems_t * t_problems ) {

  return drvRegistryInstallCode( t_text, t_len, NULL, 0, t_force, t_out, t_problems );
}

err_t drvRegistryInstallCode( const char * t_text, size_t t_len, const uint8_t * t_wasm, size_t t_wasmLen, bool t_force,
                              drv_install_t * t_out, problems_t * t_problems ) {

  drv_model_t * m   = NULL;
  err_t         err = drvLoad( t_text, t_len, true, &m, t_problems );
  err               = ERR_OK == err && m->isCode ? codeBackend( m, t_wasm, t_wasmLen, t_problems ) : err;
  err               = ERR_OK == err ? prove( m, t_wasm, t_wasmLen, t_problems ) : err;
  if ( ERR_OK != err ) {

    drvModelFree( m );
    return err;
  }
  drv_record_t * old = findRecord( m->id );
  if ( ( old && !t_force && drvVersionCompare( m->version, old->version ) <= 0 ) || ( !old && m_count >= kMaxRecords ) ) {

    err = old ? ERR_EXISTS : ERR_TOO_LARGE;
    drvModelFree( m );
    return err;
  }
  memset( t_out, 0, sizeof *t_out );
  strCopy( t_out->id, sizeof t_out->id, m->id );
  strCopy( t_out->version, sizeof t_out->version, m->version );
  t_out->replaced = NULL != old;
  return registerModel( m, DRV_SRC_INSTALLED, NULL, t_problems );
}

bool drvRegistryInUse( const char * t_id ) {

  char type[kTypeMax + 1];
  typeName( t_id, type, sizeof type );
  const catalog_entry_t * e = catalogFind( type );
  return e && e->refs > 0;
}

err_t drvRegistryRemove( const char * t_id ) {

  drv_record_t * r = findRecord( t_id );
  if ( !r ) {

    return ERR_NOT_FOUND;
  }
  if ( DRV_SRC_BUNDLED == r->source ) {

    return ERR_REFUSED;
  }
  if ( drvRegistryInUse( t_id ) ) {

    return ERR_IN_USE;
  }
  char type[kTypeMax + 1];
  typeName( t_id, type, sizeof type );
  if ( r->bundledText ) {

    drv_model_t * m = NULL;
    if ( ERR_OK == drvLoad( r->bundledText, r->bundledLen, false, &m, NULL ) ) {

      if ( m->isCode ) {

        drvModelSetBackend( m, DRV_CODE_NATIVE, 0 );  // bundled code packages run natively only
      }
      return registerModel( m, DRV_SRC_BUNDLED, NULL, NULL );
    }
  }
  catalogRemove( type );
  memmove( r, r + 1, ( size_t )( &m_records[m_count] - ( r + 1 ) ) * sizeof *r );
  m_count--;
  return ERR_OK;
}

size_t drvRegistryCount( void ) { return m_count; }

const drv_record_t * drvRegistryAt( size_t t_index ) { return t_index < m_count ? &m_records[t_index] : NULL; }

const drv_record_t * drvRegistryFind( const char * t_id ) { return findRecord( t_id ); }

const drv_model_t * drvRegistryModel( const char * t_id ) {

  char type[kTypeMax + 1];
  typeName( t_id, type, sizeof type );
  const catalog_entry_t * e = catalogFind( type );
  return e ? e->model : NULL;
}
