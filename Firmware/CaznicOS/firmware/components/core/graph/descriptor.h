// descriptor.h – Node type descriptor JSON → node_desc_t, with every check of the descriptor format.
// Native descriptors (JSON literals next to the node code) and driver-generated ones pass the same checks (PLAN §4.4).
#pragma once

#include <stdbool.h>

#include "base/err.h"
#include "graph/node.h"

// The nine palette categories, in palette order (PLAN §4.5; "custom": code logic blocks, M23 contract §2.9).
enum { kCategoryCount = 9 };
extern const char * const g_nodeCategories[kCategoryCount];

// True if t_unit (UTF-8) is one of the units of PLAN §4.2, or empty.
bool descriptorUnitKnown( const char * t_unit );

// Parses t_json into t_out. Strings in t_out point into t_json, which must outlive t_out. Every problem is added to
// t_problems with rule "descriptor" and a JSON pointer ("/inputs/2/unit"). Returns false if there was any error;
// t_out is then released already.
bool descriptorParse( const cJSON * t_json, node_desc_t * t_out, problems_t * t_problems );

// Releases the arrays of a parsed descriptor (safe on a zeroed or already released one).
void descriptorFree( node_desc_t * t_d );
