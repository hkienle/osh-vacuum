// runtime.h – The running graph (PLAN §4.3): fixed-rate tick, hot swap with state carry-over, live parameter changes
// and overrides. Contexts: runtimeTick runs in the control task; load, param, override and collect run in the link
// task; runtimeIoEnter / runtimeIoLeave bracket the io task's use of the graph. A mutex serialises the control tick
// with link-side changes and readers (telemetry).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/err.h"
#include "graph/compile.h"

enum { kOverrideTtlMax = 5000 };  // ms, PLAN §6.3 override.set

void runtimeInit( void );

// Stops and frees every graph (deinit hooks run). Tests and tools call it at exit.
void runtimeShutdown( void );

// ---------------------------------------------------------------- link context

// How a queued graph takes over from the running one (PLAN §4.3 "Hot swap").
typedef enum {
  RUNTIME_CARRY = 0,  // node state carries for nodes of the same configuration id (edits, Apply, reloads)
  RUNTIME_FRESH,      // every node starts anew: a preview left without Apply, cfg.activate (a sticky choice: a graph
                      // that replaces a queued fresh one starts fresh too)
} runtime_start_t;

// Validates t_cfg (ownership taken in every case), compiles it and queues it; the control task swaps it in at the
// start of its next tick. Returns ERR_INVALID_GRAPH with the problems, ERR_NO_MEMORY, or ERR_OK with the generation
// the new graph will have. A queued graph that was not yet swapped in is replaced. When the new graph has a node that
// moves something or sends commands (motor, brush, an actuator driver, a driver with `commands`) under an id and type
// the running graph does not have, the arm of a preview is dropped (safety.arm asks again).
err_t runtimeLoad( config_t * t_cfg, problems_t * t_problems, uint32_t * t_gen );

// Same from document text, with RUNTIME_CARRY or with the start t_start.
err_t runtimeLoadText( const char * t_text, size_t t_len, problems_t * t_problems, uint32_t * t_gen );
err_t runtimeLoadTextAs( const char * t_text, size_t t_len, runtime_start_t t_start, problems_t * t_problems,
                         uint32_t * t_gen );

// cfg.rename of the running configuration: the next swap treats t_from and t_to as one configuration, so its nodes
// carry across the new id (no Start pulse; Remember and Timer go on under the new id).
void runtimeRenamed( const char * t_from, const char * t_to );

// The configuration document of the newest graph (queued or active) as text (memAlloc; free with memFree) and its
// generation; NULL when there is none. graph.get uses it so a reply right after a load already shows the new graph.
char * runtimePrintLatest( uint32_t * t_gen );

// Live parameter change (graph.param). Non-structural parameters change in place and call the node's param hook;
// structural ones (`rebuild`) recompile through runtimeLoad. The running document is updated so graph.get returns it.
// Errors: ERR_NOT_FOUND (no graph, node or parameter), ERR_INVALID_GRAPH (value invalid, see problems), ERR_BUSY
// (a swap is pending).
err_t runtimeParam( const char * t_node, const char * t_param, const cJSON * t_value, problems_t * t_problems,
                    uint32_t * t_gen );

// Set values (graph/layers.h): changes a settable parameter of the running graph in place, without touching the
// document, after the caller changed the layer. t_value NULL puts the document's value back. Errors as runtimeParam,
// plus ERR_REFUSED for a parameter that is not settable or (with a value) not pinned in the running document's
// `settings`.
err_t runtimeParamValue( const char * t_node, const char * t_param, const cJSON * t_value, problems_t * t_problems );

// Forces a port ("node.port", output or input) to t_value for t_ttlMs (1…5000). Refreshing an existing override
// replaces it. Errors: ERR_NOT_FOUND, ERR_BAD_ARGS (value type, ttl), ERR_BUSY (table full).
err_t runtimeOverrideSet( const char * t_port, const cJSON * t_value, uint32_t t_ttlMs );

// Clears the override of one port, or all when t_port is NULL. False if there was none.
bool runtimeOverrideClear( const char * t_port );

// Frees a replaced graph once the io task no longer uses it. Call every link step.
void runtimeCollect( void );

// ---------------------------------------------------------------- control context

// One 10 ms tick: swap in a queued graph, expire overrides, evaluate all nodes in order, run post hooks.
void runtimeTick( void );

// ---------------------------------------------------------------- readers

// Hold the lock while reading the active graph's values from another task.
void runtimeLock( void );
void runtimeUnlock( void );

const graph_t * runtimeGraph( void );       // active graph, NULL when none
uint32_t        runtimeGeneration( void );  // generation of the active graph, 0 when none
bool            runtimeSwapPending( void );
uint32_t        runtimeTicks( void );       // ticks since boot
void            runtimeTickStats( uint32_t * t_lastUs, uint32_t * t_maxUs );
void            runtimeTickStatsReset( void );

// ---------------------------------------------------------------- io context

// The graph whose I/O hooks the io task may run until runtimeIoLeave (NULL when none, or while a swap waits for the
// io task to step out: the swap copies node state the io task writes).
graph_t * runtimeIoEnter( void );
void      runtimeIoLeave( void );

// The replaced graph while its I/O nodes still need their stop hooks (NULL otherwise). The io task runs them and then
// calls runtimeIoRetiredDone; until then the graph is not freed.
graph_t * runtimeIoRetired( void );
void      runtimeIoRetiredDone( void );
