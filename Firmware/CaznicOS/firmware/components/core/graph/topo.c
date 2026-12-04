// topo.c – Evaluation order of a graph: Kahn's algorithm, deterministic tie-break by node id, unit delays as sources.
// At most 64 nodes and 160 links, so the quadratic selection of the next node is cheaper than a heap.
#include "graph/topo.h"

#include <string.h>

#include "caznic/limits.h"

static bool counts( const topo_edge_t * t_e, const bool * t_delay ) { return !t_delay[t_e->to]; }

// Index of the ready node (in-degree 0, not yet placed) with the smallest id, or -1.
static int nextReady( uint16_t t_count, const uint16_t * t_indeg, const bool * t_placed, const char * const * t_ids ) {

  int best = -1;
  for ( uint16_t k = 0; k < t_count; ++k ) {

    if ( !t_placed[k] && 0 == t_indeg[k] && ( best < 0 || strcmp( t_ids[k], t_ids[best] ) < 0 ) ) {

      best = k;
    }
  }
  return best;
}

uint16_t topoOrder( uint16_t t_count, const topo_edge_t * t_edges, uint16_t t_edgeCount, const bool * t_delay,
                    const char * const * t_ids, uint16_t * t_order ) {

  uint16_t indeg[kMaxNodes]  = { 0 };
  bool     placed[kMaxNodes] = { false };
  uint16_t done              = 0;
  if ( t_count > kMaxNodes ) {

    return 0;
  }
  for ( uint16_t e = 0; e < t_edgeCount; ++e ) {

    indeg[t_edges[e].to] += counts( &t_edges[e], t_delay );
  }
  for ( int k = nextReady( t_count, indeg, placed, t_ids ); k >= 0; k = nextReady( t_count, indeg, placed, t_ids ) ) {

    placed[k]       = true;
    t_order[done++] = (uint16_t)k;
    for ( uint16_t e = 0; e < t_edgeCount; ++e ) {

      if ( t_edges[e].from == k && counts( &t_edges[e], t_delay ) ) {

        indeg[t_edges[e].to]--;
      }
    }
  }
  return done;
}
