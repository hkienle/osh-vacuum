// compile.c – Validated configuration → executable graph. Measures the arena first so a graph is one allocation,
// then lays out every node with exactly the same sequence of allocations (slot() mirrors take()).
#include "graph/compile.h"

#include <string.h>

#include "base/mem.h"
#include "graph/layers.h"
#include "graph/params.h"
#include "graph/resources.h"
#include "graph/validate.h"

static size_t slot( size_t t_size ) { return arenaAlign( t_size ? t_size : 1 ); }

static void * take( arena_t * t_a, size_t t_size ) { return arenaAlloc( t_a, t_size ); }

static uint8_t textPorts( const port_desc_t * t_ports, uint8_t t_count ) {

  uint8_t n = 0;
  for ( uint8_t k = 0; k < t_count; ++k ) {

    n += VAL_TEXT == t_ports[k].type;
  }
  return n;
}

// Arena bytes of one node; must match allocNode exactly.
static size_t nodeFootprint( const catalog_entry_t * t_e ) {

  const node_desc_t * d   = &t_e->desc;
  size_t              res = (size_t)cJSON_GetArraySize( d->resources );
  size_t              s   = slot( d->outCount * sizeof( value_t ) ) + slot( d->outCount * sizeof( char * ) ) +
              textPorts( d->outputs, d->outCount ) * slot( kTextMax + 1 ) + slot( d->inCount * sizeof( in_bind_t ) ) +
              textPorts( d->inputs, d->inCount ) * slot( kTextMax + 1 ) + slot( d->paramCount * sizeof( param_val_t ) ) +
              slot( t_e->stateSize ) + slot( res * sizeof( char * ) ) + res * slot( kTypeMax + 1 );
  for ( uint8_t k = 0; k < d->paramCount; ++k ) {

    s += paramStrCap( &d->params[k] ) ? slot( paramStrCap( &d->params[k] ) ) : 0;
  }
  return s;
}

static size_t graphFootprint( const config_t * t_cfg ) {

  size_t s = slot( t_cfg->nodeCount * sizeof( node_ctx_t ) ) + 2 * slot( t_cfg->nodeCount * sizeof( uint16_t ) );
  for ( uint16_t k = 0; k < t_cfg->nodeCount; ++k ) {

    s += nodeFootprint( t_cfg->nodes[k].entry );
  }
  return s;
}

// ---------------------------------------------------------------- one node

static void allocPorts( arena_t * t_a, node_ctx_t * t_n ) {

  const node_desc_t * d = t_n->desc;
  t_n->out              = take( t_a, d->outCount * sizeof( value_t ) );
  t_n->outText          = take( t_a, d->outCount * sizeof( char * ) );
  for ( uint8_t k = 0; t_n->out && t_n->outText && k < d->outCount; ++k ) {

    t_n->outText[k] = VAL_TEXT == d->outputs[k].type ? take( t_a, kTextMax + 1 ) : NULL;
    outInvalid( t_n, k );
  }
  t_n->in = take( t_a, d->inCount * sizeof( in_bind_t ) );
  for ( uint8_t k = 0; t_n->in && k < d->inCount; ++k ) {

    t_n->in[k].textBuf  = VAL_TEXT == d->inputs[k].type ? take( t_a, kTextMax + 1 ) : NULL;
    t_n->in[k].defParam = NULL;
  }
}

// A set value runs only for a parameter this document pins: one that a dropped preview pinned stays without effect.
static void allocParams( arena_t * t_a, node_ctx_t * t_n, const config_t * t_cfg, const cfg_node_t * t_c ) {

  const node_desc_t * d = t_n->desc;
  t_n->params           = take( t_a, d->paramCount * sizeof( param_val_t ) );
  for ( uint8_t k = 0; t_n->params && k < d->paramCount; ++k ) {

    char why[64];
    t_n->params[k].strCap = paramStrCap( &d->params[k] );
    t_n->params[k].str    = t_n->params[k].strCap ? take( t_a, t_n->params[k].strCap ) : NULL;
    if ( !t_a->failed ) {

      bool pinned = layersPinned( t_cfg, t_c->id, d->params[k].id );
      layersParam( t_c, &d->params[k], pinned, &t_n->params[k], why, sizeof why );
    }
  }
  for ( uint8_t k = 0; t_n->in && t_n->params && k < d->inCount; ++k ) {

    t_n->in[k].defParam = d->inputs[k].param >= 0 ? &t_n->params[d->inputs[k].param] : NULL;
  }
}

static void allocResources( arena_t * t_a, node_ctx_t * t_n ) {

  const node_desc_t * d = t_n->desc;
  t_n->resCount         = (uint8_t)cJSON_GetArraySize( d->resources );
  t_n->res              = take( t_a, t_n->resCount * sizeof( char * ) );
  for ( uint8_t k = 0; t_n->res && k < t_n->resCount; ++k ) {

    t_n->res[k] = take( t_a, kTypeMax + 1 );
    if ( t_n->res[k] && t_n->params ) {

      resourceExpand( cJSON_GetArrayItem( d->resources, k )->valuestring, d, t_n->params, t_n->res[k], kTypeMax + 1 );
    }
  }
}

static void allocNode( graph_t * t_g, uint16_t t_k ) {

  node_ctx_t *            n = &t_g->nodes[t_k];
  const cfg_node_t *      c = &t_g->cfg->nodes[t_k];
  const catalog_entry_t * e = c->entry;
  n->entry                  = e;
  n->type                   = e->vt;
  n->desc                   = &e->desc;
  n->id                     = c->id;
  n->cfgId                  = t_g->cfg->id;
  n->index                  = t_k;
  n->status                 = NODE_OK;
  allocPorts( &t_g->arena, n );
  allocParams( &t_g->arena, n, t_g->cfg, c );
  n->state = take( &t_g->arena, e->stateSize );
  allocResources( &t_g->arena, n );
}

// ---------------------------------------------------------------- graph

static void bindLinks( graph_t * t_g ) {

  for ( uint16_t k = 0; k < t_g->cfg->linkCount; ++k ) {

    const cfg_link_t * l   = &t_g->cfg->links[k];
    node_ctx_t *       src = &t_g->nodes[l->from];
    in_bind_t *        b   = &t_g->nodes[l->to].in[l->toIn];
    b->src                 = &src->out[l->fromOut];
    b->srcPort             = &src->desc->outputs[l->fromOut];
  }
}

static bool buildOrder( graph_t * t_g ) {

  if ( validateOrder( t_g->cfg, t_g->order ) != t_g->count ) {

    return false;
  }
  for ( uint16_t k = 0; k < t_g->count; ++k ) {

    if ( t_g->nodes[t_g->order[k]].type->post ) {

      t_g->post[t_g->postCount++] = t_g->order[k];
    }
  }
  return true;
}

static bool resolved( const config_t * t_cfg ) {

  for ( uint16_t k = 0; k < t_cfg->nodeCount; ++k ) {

    if ( !t_cfg->nodes[k].entry ) {

      return false;
    }
  }
  for ( uint16_t k = 0; k < t_cfg->linkCount; ++k ) {

    if ( t_cfg->links[k].fromOut < 0 || t_cfg->links[k].toIn < 0 ) {

      return false;
    }
  }
  return t_cfg->nodeCount <= kMaxNodes && t_cfg->linkCount <= kMaxLinks;
}

err_t graphCompile( config_t * t_cfg, graph_t ** t_out ) {

  *t_out = NULL;
  if ( !resolved( t_cfg ) ) {

    return ERR_INVALID_GRAPH;
  }
  graph_t * g = memCalloc( sizeof *g, MEM_BIG );
  if ( !g || !arenaCreate( &g->arena, graphFootprint( t_cfg ), MEM_BIG ) ) {

    memFree( g );
    return ERR_NO_MEMORY;
  }
  g->cfg   = t_cfg;
  g->count = t_cfg->nodeCount;
  g->nodes = take( &g->arena, g->count * sizeof( node_ctx_t ) );
  g->order = take( &g->arena, g->count * sizeof( uint16_t ) );
  g->post  = take( &g->arena, g->count * sizeof( uint16_t ) );
  for ( uint16_t k = 0; !g->arena.failed && k < g->count; ++k ) {

    allocNode( g, k );
  }
  if ( g->arena.failed || !buildOrder( g ) ) {

    err_t err = g->arena.failed ? ERR_INTERNAL : ERR_INVALID_GRAPH;
    arenaDestroy( &g->arena );
    memFree( g );
    return err;
  }
  bindLinks( g );
  for ( uint16_t k = 0; k < g->count; ++k ) {

    catalogRetain( g->nodes[k].entry );
  }
  *t_out = g;
  return ERR_OK;
}

void graphFree( graph_t * t_g ) {

  if ( !t_g ) {

    return;
  }
  for ( uint16_t k = 0; k < t_g->count; ++k ) {

    catalogRelease( t_g->nodes[k].entry );
  }
  arenaDestroy( &t_g->arena );
  configFree( t_g->cfg );
  memFree( t_g );
}

int graphFindNode( const graph_t * t_g, const char * t_id ) {

  for ( uint16_t k = 0; t_g && k < t_g->count; ++k ) {

    if ( 0 == strcmp( t_g->nodes[k].id, t_id ) ) {

      return k;
    }
  }
  return -1;
}

static int portIndex( const port_desc_t * t_ports, uint8_t t_count, const char * t_id ) {

  for ( uint8_t k = 0; k < t_count; ++k ) {

    if ( 0 == strcmp( t_ports[k].id, t_id ) ) {

      return k;
    }
  }
  return -1;
}

int graphOutputIndex( const node_ctx_t * t_n, const char * t_id ) { return portIndex( t_n->desc->outputs, t_n->desc->outCount, t_id ); }

int graphInputIndex( const node_ctx_t * t_n, const char * t_id ) { return portIndex( t_n->desc->inputs, t_n->desc->inCount, t_id ); }
