// assets.c – Turns the generated table of embedded files into the core_file_t list the core expects.
// The lengths are link-time symbols, not constants, so the list is built once at boot.
#include "assets.h"

#include "caznic/limits.h"

static core_file_t m_drivers[kMaxCatalogTypes];
static core_file_t m_defaultConfig;

static core_file_t fileOf( const asset_ref_t * t_ref ) {

  return ( core_file_t ){ .name = t_ref->name, .text = t_ref->text, .len = *t_ref->length };
}

void assetsFill( core_platform_t * t_platform ) {

  size_t count = g_assetDriverCount < kMaxCatalogTypes ? g_assetDriverCount : kMaxCatalogTypes;
  for ( size_t k = 0; k < count; ++k ) {

    m_drivers[k] = fileOf( &g_assetDrivers[k] );
  }
  m_defaultConfig            = fileOf( &g_assetDefaultConfig );
  t_platform->drivers        = m_drivers;
  t_platform->driverCount    = count;
  t_platform->defaultConfig  = &m_defaultConfig;
}
