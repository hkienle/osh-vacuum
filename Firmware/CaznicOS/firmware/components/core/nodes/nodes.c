// nodes.c – Registration of the native node types of node_list.def and helpers shared by node files.
#include "nodes/nodes.h"

#include <stdio.h>
#include <string.h>

#include "graph/catalog.h"

static const node_type_t * const kNodes[] = {
#define NODE( t_name ) &g_node_##t_name,
#include "nodes/node_list.def"
#undef NODE
};

int nodesRegister( problems_t * t_problems ) {

  int failed = 0;
  for ( size_t k = 0; k < sizeof kNodes / sizeof kNodes[0]; ++k ) {

    failed += ERR_OK != catalogAddNative( kNodes[k], t_problems );
  }
  return failed;
}

bool nodeRising( bool * t_last, bool t_now ) {

  bool rising = t_now && !*t_last;
  *t_last     = t_now;
  return rising;
}

float nodeClamp( float t_v, float t_a, float t_b ) {

  float lo = t_a < t_b ? t_a : t_b;
  float hi = t_a < t_b ? t_b : t_a;
  return t_v < lo ? lo : t_v > hi ? hi : t_v;
}

int nodeEnumIndex( const node_ctx_t * t_n, const char * t_id, const char * const * t_options, int t_def ) {

  const char * v = paramStr( t_n, t_id );
  for ( int k = 0; t_options[k]; ++k ) {

    if ( 0 == strcmp( t_options[k], v ) ) {

      return k;
    }
  }
  return t_def;
}

bool nodeNewConfig( char * t_seen, const node_ctx_t * t_n ) {

  const char * id = t_n->cfgId && t_n->cfgId[0] ? t_n->cfgId : "-";  // "-": a graph without an id
  if ( 0 == strcmp( t_seen, id ) ) {

    return false;
  }
  snprintf( t_seen, kCfgIdMax + 1, "%s", id );
  return true;
}
