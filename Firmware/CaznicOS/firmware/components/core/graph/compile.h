// compile.h – Validated configuration → executable graph: node contexts with value slots, input bindings, parameter
// values, state and expanded resources in one arena, plus the evaluation order (PLAN §4.3).
#pragma once

#include <stdint.h>

#include "base/arena.h"
#include "base/err.h"
#include "graph/config.h"

typedef struct graph graph_t;

struct graph {
  arena_t      arena;
  config_t *   cfg;        // the source document (owned): ids, graph.get, settings
  uint32_t     gen;        // generation, assigned by the runtime; telemetry maps refer to it
  node_ctx_t * nodes;      // configuration order
  uint16_t     count;
  uint16_t *   order;      // evaluation order (indices into nodes)
  uint16_t *   post;       // nodes with a post hook (unit delays), in evaluation order
  uint16_t     postCount;
};

// Builds the executable form of t_cfg, which must have passed validateConfig. On success the graph owns t_cfg and
// holds a reference on every catalog entry it uses; on failure (ERR_NO_MEMORY, ERR_INVALID_GRAPH) t_cfg still belongs
// to the caller. Node init hooks are not called here (the runtime does that at the swap).
err_t graphCompile( config_t * t_cfg, graph_t ** t_out );

// Frees a graph, its configuration and its catalog references. Does not call deinit hooks.
void graphFree( graph_t * t_g );

// Index of a node by id, -1 if absent.
int graphFindNode( const graph_t * t_g, const char * t_id );

// Index of an output / input port of a node by id, -1 if absent.
int graphOutputIndex( const node_ctx_t * t_n, const char * t_id );
int graphInputIndex( const node_ctx_t * t_n, const char * t_id );
