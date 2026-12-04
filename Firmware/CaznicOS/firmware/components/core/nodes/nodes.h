// nodes.h – Native node types: declarations generated from node_list.def, their registration with the catalog, and
// small helpers shared by the node files (edges, clamping, string enums).
#pragma once

#include <stdbool.h>

#include "base/err.h"
#include "graph/node.h"

#define NODE( t_name ) extern const node_type_t g_node_##t_name;
#include "nodes/node_list.def"
#undef NODE

// Registers every native node type with the catalog (call after catalogInit). Descriptor problems are added to
// t_problems (may be NULL). Returns the number of types that could not be registered (0 in a correct build).
int nodesRegister( problems_t * t_problems );

// True on a rising edge (t_now true while *t_last was false); stores t_now in *t_last.
bool nodeRising( bool * t_last, bool t_now );

// t_v limited to the range between t_a and t_b (in either order).
float nodeClamp( float t_v, float t_a, float t_b );

// True when the node runs in another configuration than the one t_seen (kCfgIdMax + 1 bytes of node state) holds,
// and on the first call; then t_seen takes the node's configuration id. Node state carries over when a node with the
// same id and type is in the next configuration: this tells a new start from a carried one.
bool nodeNewConfig( char * t_seen, const node_ctx_t * t_n );

// Position of string enum parameter t_id's value in the NULL-terminated list t_options, t_def if not found.
int nodeEnumIndex( const node_ctx_t * t_n, const char * t_id, const char * const * t_options, int t_def );
