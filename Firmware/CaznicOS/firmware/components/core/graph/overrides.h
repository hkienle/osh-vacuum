// overrides.h – Forced port values (override.set, PLAN §4.3): a fixed table of entries bound to the active graph.
// An overridden input replaces its link; an overridden output replaces the node's result after its tick.
// Called by the runtime only, under its lock.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "base/err.h"
#include "graph/compile.h"

// Drops every entry (no graph bound).
void overridesReset( void );

// Forces "node.port" of t_g to t_value until tick t_untilTick. ERR_NOT_FOUND, ERR_BAD_ARGS (value does not fit the
// port type), ERR_BUSY (table full).
err_t overridesSet( graph_t * t_g, const char * t_port, const cJSON * t_value, uint32_t t_untilTick );

// Clears one port's entry, or every entry when t_port is NULL. False if nothing was cleared.
bool overridesClear( graph_t * t_g, const char * t_port );

// Clears entries whose time is up.
void overridesExpire( graph_t * t_g, uint32_t t_tick );

// Binds the table to a newly swapped-in graph; entries whose port no longer exists (or changed type) are dropped.
void overridesBind( graph_t * t_g );

// Writes the forced values of a node's overridden outputs (after its tick).
void overridesApplyOutputs( node_ctx_t * t_n );
