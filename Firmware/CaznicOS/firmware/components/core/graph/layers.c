// layers.c – The hardware profile and the set values in memory (layers.h).
#include "graph/layers.h"

#include <stdio.h>
#include <string.h>

#include "graph/params.h"

static cJSON * m_hardware;
static cJSON * m_values;

static void replace( cJSON ** t_slot, cJSON * t_new ) {

  cJSON_Delete( *t_slot );
  *t_slot = cJSON_IsObject( t_new ) ? t_new : cJSON_CreateObject();
  if ( t_new && *t_slot != t_new ) {

    cJSON_Delete( t_new );
  }
}

void layersInit( void ) {

  replace( &m_hardware, NULL );
  replace( &m_values, NULL );
}

void layersShutdown( void ) {

  cJSON_Delete( m_hardware );
  cJSON_Delete( m_values );
  m_hardware = NULL;
  m_values   = NULL;
}

void layersSetHardware( cJSON * t_profile ) { replace( &m_hardware, t_profile ); }

const cJSON * layersHardware( void ) {

  if ( !m_hardware ) {

    replace( &m_hardware, NULL );
  }
  return m_hardware;
}

void layersSetValues( cJSON * t_values ) { replace( &m_values, t_values ); }

const cJSON * layersValues( void ) {

  if ( !m_values ) {

    replace( &m_values, NULL );
  }
  return m_values;
}

bool layersKey( char * t_out, const char * t_a, const char * t_b ) {

  int n = snprintf( t_out, kLayerKeyMax, "%s.%s", t_a, t_b );
  return n > 0 && n < kLayerKeyMax;
}

static const cJSON * lookup( const cJSON * t_layer, const char * t_a, const char * t_b ) {

  char key[kLayerKeyMax];
  return t_layer && t_a && t_b && layersKey( key, t_a, t_b ) ? cJSON_GetObjectItemCaseSensitive( t_layer, key ) : NULL;
}

const cJSON * layersHardwareValue( const char * t_type, const char * t_param ) {

  return lookup( m_hardware, t_type, t_param );
}

const cJSON * layersSetValue( const char * t_node, const char * t_param ) { return lookup( m_values, t_node, t_param ); }

bool layersSettable( const param_desc_t * t_d ) { return !t_d->rebuild && !t_d->hardware && PT_EXPR != t_d->type; }

bool layersPinned( const config_t * t_cfg, const char * t_node, const char * t_param ) {

  for ( uint16_t k = 0; t_cfg && k < t_cfg->settingCount; ++k ) {

    const cfg_setting_t * s = &t_cfg->settings[k];
    if ( s->node && s->param && 0 == strcmp( s->node, t_node ) && 0 == strcmp( s->param, t_param ) ) {

      return true;
    }
  }
  return false;
}

bool layersParam( const cfg_node_t * t_n, const param_desc_t * t_d, bool t_setValues, param_val_t * t_out, char * t_why,
                  size_t t_whyLen ) {

  char          why[64];
  const cJSON * set = t_setValues && layersSettable( t_d ) ? layersSetValue( t_n->id, t_d->id ) : NULL;
  if ( set && paramParse( t_d, set, t_out, why, sizeof why ) ) {

    return true;
  }
  const cJSON * own = cJSON_GetObjectItemCaseSensitive( t_n->params, t_d->id );
  const cJSON * hw  = !own && t_d->hardware ? layersHardwareValue( t_n->type, t_d->id ) : NULL;
  if ( hw && paramParse( t_d, hw, t_out, why, sizeof why ) ) {

    return true;
  }
  return paramFromConfig( t_d, t_n->params, t_out, t_why, t_whyLen );
}
