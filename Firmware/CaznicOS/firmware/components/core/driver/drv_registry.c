// drv_registry.c – Records of known drivers and their catalog entries. A registered model is owned by its catalog
// entry (freed with it), so a running graph keeps a replaced version alive until it is swapped out.
#include "driver/drv_registry.h"

#include <stdio.h>
#include <string.h>

#include "base/log.h"
#include "base/mem.h"
#include "caznic/limits.h"
#include "driver/drv_load.h"
#include "driver/drv_node.h"
#include "graph/catalog.h"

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

// Hands a loaded model to the catalog as `drv:<id>` (replacing a registered version).
static err_t enter( drv_model_t * t_m, problems_t * t_problems ) {

  char             type[kTypeMax + 1];
  catalog_driver_t drv = { .type = type, .rev = 1, .vt = &g_drvNodeType, .descriptor = t_m->descriptor,
                           .stateSize = drvNodeStateSize( t_m ), .model = t_m, .freeModel = freeModel,
                           .busMaxHz = t_m->speedHz };
  typeName( t_m->id, type, sizeof type );
  t_m->descriptor = NULL;  // ownership passes to the catalog
  return catalogAddDriver( &drv, t_problems );
}

static drv_record_t * record( const drv_model_t * t_m, drv_source_t t_src ) {

  drv_record_t * r = findRecord( t_m->id );
  if ( !r && m_count < kMaxRecords ) {

    r = &m_records[m_count++];
    memset( r, 0, sizeof *r );
    strCopy( r->id, sizeof r->id, t_m->id );
  }
  if ( r ) {

    strCopy( r->version, sizeof r->version, t_m->version );
    strCopy( r->name, sizeof r->name, t_m->name );
    strCopy( r->kind, sizeof r->kind, t_m->kind );
    r->source = (uint8_t)t_src;
  }
  return r;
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

      drv_record_t * r = record( m, DRV_SRC_BUNDLED );
      r->bundledText   = t_files[k].text;
      r->bundledLen    = t_files[k].len;
      strCopy( r->bundledVersion, sizeof r->bundledVersion, m->version );
      err = enter( m, t_problems );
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

err_t drvRegistryInstall( const char * t_text, size_t t_len, bool t_force, drv_install_t * t_out, problems_t * t_problems ) {

  drv_model_t * m   = NULL;
  err_t         err = drvLoad( t_text, t_len, false, &m, t_problems );
  if ( ERR_OK != err ) {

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
  record( m, DRV_SRC_INSTALLED );
  return enter( m, t_problems );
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

      record( m, DRV_SRC_BUNDLED );
      return enter( m, NULL );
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
