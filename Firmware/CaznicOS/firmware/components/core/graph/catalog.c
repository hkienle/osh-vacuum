// catalog.c – Registry of node types: native types and driver types, parsed descriptors, published catalog JSON.
// Only the link context changes the catalog (boot, driver install); graphs keep retired entries alive.
#include "graph/catalog.h"

#include <string.h>

#include "base/codec.h"
#include "base/json.h"
#include "base/log.h"
#include "base/mem.h"
#include "graph/descriptor.h"
#include "graph/params.h"

static catalog_entry_t * m_entries[kMaxCatalogTypes];
static uint16_t          m_count;
static uint32_t          m_hash;
static bool              m_hashValid;

static void entryFree( catalog_entry_t * t_e ) {

  descriptorFree( &t_e->desc );
  cJSON_Delete( t_e->json );
  if ( t_e->model && t_e->freeModel ) {

    t_e->freeModel( t_e->model );
  }
  memFree( t_e );
}

// Takes an entry out of service; it is freed now or when the last graph releases it.
static void retire( catalog_entry_t * t_e ) {

  t_e->retired = true;
  if ( 0 == t_e->refs ) {

    entryFree( t_e );
  }
}

void catalogInit( void ) {

  catalogShutdown();
}

void catalogShutdown( void ) {

  for ( uint16_t k = 0; k < m_count; ++k ) {

    retire( m_entries[k] );
    m_entries[k] = NULL;
  }
  m_count     = 0;
  m_hashValid = false;
}

// Builds the published form: type and rev first, then the descriptor's keys, then source; missing lists become [].
static cJSON * publishedJson( const char * t_type, uint8_t t_rev, bool t_driver, cJSON * t_desc ) {

  static const char * const kLists[] = { "inputs", "outputs", "params", "resources" };
  cJSON *                   out      = cJSON_CreateObject();
  cJSON_AddStringToObject( out, "type", t_type );
  cJSON_AddNumberToObject( out, "rev", t_rev );
  while ( t_desc->child ) {

    cJSON * item = cJSON_DetachItemViaPointer( t_desc, t_desc->child );
    bool    ours = 0 == strcmp( item->string, "type" ) || 0 == strcmp( item->string, "rev" ) ||
                0 == strcmp( item->string, "source" );
    if ( ours ) {

      cJSON_Delete( item );  // reserved keys are set by the catalog
      continue;
    }
    cJSON_AddItemToObject( out, item->string, item );
  }
  cJSON_Delete( t_desc );
  for ( size_t k = 0; k < sizeof kLists / sizeof kLists[0]; ++k ) {

    if ( !cJSON_GetObjectItemCaseSensitive( out, kLists[k] ) ) {

      cJSON_AddItemToObject( out, kLists[k], cJSON_CreateArray() );
    }
  }
  cJSON_AddStringToObject( out, "source", t_driver ? "driver" : "native" );
  return out;
}

static int indexOf( const char * t_type ) {

  for ( uint16_t k = 0; k < m_count; ++k ) {

    if ( 0 == strcmp( m_entries[k]->type, t_type ) ) {

      return k;
    }
  }
  return -1;
}

// Parses the descriptor of a prepared entry and lists it (replacing an entry of the same type if t_replace).
static err_t enter( catalog_entry_t * t_e, bool t_replace, problems_t * t_problems ) {

  problem_t  local[4];
  problems_t own;
  problemsInit( &own, local, 4 );
  problems_t * list = t_problems ? t_problems : &own;
  uint16_t     errs = list->errors;
  int          at   = indexOf( t_e->type );
  err_t        err  = ( at >= 0 && !t_replace ) ? ERR_EXISTS : ( at < 0 && m_count >= kMaxCatalogTypes ) ? ERR_TOO_LARGE : ERR_OK;
  if ( ERR_OK == err && !descriptorParse( t_e->json, &t_e->desc, list ) ) {

    err = ERR_INVALID_DRIVER;
    logWrite( HAL_LOG_ERROR, "node type %s: invalid descriptor (%u problems)", t_e->type, (unsigned)( list->errors - errs ) );
  }
  if ( ERR_OK != err ) {

    entryFree( t_e );
    return err;
  }
  if ( at >= 0 ) {

    retire( m_entries[at] );  // replaced in place: catalog order stays stable
    m_entries[at] = t_e;
  }
  else {

    m_entries[m_count++] = t_e;
  }
  m_hashValid = false;
  return ERR_OK;
}

err_t catalogAddNative( const node_type_t * t_type, problems_t * t_problems ) {

  catalog_entry_t * e    = memCalloc( sizeof *e, MEM_BIG );
  cJSON *           desc = jsonParse( t_type->descriptor, strlen( t_type->descriptor ) );
  if ( !e || !desc || strlen( t_type->type ) > kTypeMax ) {

    logWrite( HAL_LOG_ERROR, "node type %s: descriptor is not valid JSON", t_type->type );
    cJSON_Delete( desc );
    memFree( e );
    return ERR_INVALID_DRIVER;
  }
  strCopy( e->type, sizeof e->type, t_type->type );
  e->rev       = t_type->rev;
  e->vt        = t_type;
  e->stateSize = t_type->stateSize;
  e->json      = publishedJson( t_type->type, t_type->rev, false, desc );
  return enter( e, false, t_problems );
}

err_t catalogAddDriver( const catalog_driver_t * t_drv, problems_t * t_problems ) {

  catalog_entry_t * e = memCalloc( sizeof *e, MEM_BIG );
  if ( !e || strlen( t_drv->type ) > kTypeMax ) {

    cJSON_Delete( t_drv->descriptor );
    if ( t_drv->model && t_drv->freeModel ) {

      t_drv->freeModel( t_drv->model );
    }
    memFree( e );
    return ERR_INVALID_DRIVER;
  }
  strCopy( e->type, sizeof e->type, t_drv->type );
  e->rev       = t_drv->rev;
  e->isDriver  = true;
  e->vt        = t_drv->vt;
  e->stateSize = t_drv->stateSize;
  e->model     = t_drv->model;
  e->busMaxHz  = t_drv->busMaxHz;
  e->busMinHz  = t_drv->busMinHz;
  e->freeModel = t_drv->freeModel;
  e->json      = publishedJson( t_drv->type, t_drv->rev, true, t_drv->descriptor );
  return enter( e, true, t_problems );
}

bool catalogRemove( const char * t_type ) {

  int at = indexOf( t_type );
  if ( at < 0 ) {

    return false;
  }
  catalog_entry_t * e = m_entries[at];
  memmove( &m_entries[at], &m_entries[at + 1], ( m_count - (uint16_t)at - 1 ) * sizeof m_entries[0] );
  m_entries[--m_count] = NULL;
  retire( e );
  m_hashValid = false;
  return true;
}

const catalog_entry_t * catalogFind( const char * t_type ) {

  int at = t_type ? indexOf( t_type ) : -1;
  return at < 0 ? NULL : m_entries[at];
}

bool catalogHasI2cAddr( const catalog_entry_t * t_e, uint8_t t_addr ) {

  const cJSON * addrs = jsonGet( jsonGet( jsonGet( t_e ? t_e->json : NULL, "driver" ), "i2c" ), "addr" );
  const cJSON * a     = NULL;
  cJSON_ArrayForEach( a, addrs ) {

    unsigned v = 0;
    if ( paramAddrParse( a, &v ) && v == t_addr ) {

      return true;
    }
  }
  return false;
}

uint16_t catalogCount( void ) { return m_count; }

const catalog_entry_t * catalogAt( uint16_t t_index ) { return t_index < m_count ? m_entries[t_index] : NULL; }

void catalogRetain( const catalog_entry_t * t_e ) { ( (catalog_entry_t *)t_e )->refs++; }

void catalogRelease( const catalog_entry_t * t_e ) {

  catalog_entry_t * e = (catalog_entry_t *)t_e;
  if ( e->refs > 0 && 0 == --e->refs && e->retired ) {

    entryFree( e );
  }
}

cJSON * catalogJson( void ) {

  cJSON * arr = cJSON_CreateArray();
  for ( uint16_t k = 0; k < m_count; ++k ) {

    cJSON_AddItemToArray( arr, cJSON_Duplicate( m_entries[k]->json, true ) );
  }
  return arr;
}

uint32_t catalogHash( void ) {

  if ( m_hashValid ) {

    return m_hash;
  }
  uint32_t crc = 0;
  for ( uint16_t k = 0; k < m_count; ++k ) {

    char * text = jsonPrint( m_entries[k]->json );
    crc         = text ? codecCrc32( crc, text, strlen( text ) ) : crc;
    memFree( text );
  }
  m_hash      = crc;
  m_hashValid = true;
  return crc;
}
