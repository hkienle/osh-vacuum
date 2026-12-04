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

// True on the first call after the node started anew (t_seen, kCfgIdMax + 1 bytes of node state, still empty); t_seen
// takes the node's configuration id. Node state carries over only within one configuration (PLAN §4.3), also across
// cfg.rename, where t_seen silently takes the new id: this tells a new start from a carried one.
bool nodeNewConfig( char * t_seen, const node_ctx_t * t_n );

// True if a node of type t_type with document parameters t_params (may be NULL) keeps a value through power-off
// (services/remember.h): Remember, and Timer unless "keep" is false.
bool nodeKeepsValue( const char * t_type, const cJSON * t_params );

// After rememberPut: a full table becomes the node's error `full` (and one log line), which goes again once a value
// is kept.
void nodeKept( node_ctx_t * t_n, bool t_kept );

// Position of string enum parameter t_id's value in the NULL-terminated list t_options, t_def if not found.
int nodeEnumIndex( const node_ctx_t * t_n, const char * t_id, const char * const * t_options, int t_def );
