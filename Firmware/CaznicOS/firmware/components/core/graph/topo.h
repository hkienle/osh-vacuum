// topo.h – Evaluation order of a graph (PLAN §4.3): Kahn's algorithm with ties broken by node id, unit delays
// (`previous`) ordered as sources so that feedback through them is not a cycle.
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
  uint16_t from;  // node index of the link source
  uint16_t to;    // node index of the link target
} topo_edge_t;

// Orders t_count nodes (at most kMaxNodes). Edges into a node with t_delay[node] set are ignored: a unit delay reads
// last tick's input, so it may run first. Among ready nodes the smallest id (strcmp) goes first. Writes the ordered
// nodes to t_order and returns how many could be ordered; fewer than t_count means the rest lie on or behind a cycle.
uint16_t topoOrder( uint16_t t_count, const topo_edge_t * t_edges, uint16_t t_edgeCount, const bool * t_delay,
                    const char * const * t_ids, uint16_t * t_order );
