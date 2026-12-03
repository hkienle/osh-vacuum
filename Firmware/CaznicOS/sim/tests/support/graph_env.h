// graph_env.h – Fixture for graph tests: catalog with every native node type, runtime, configurations written with
// single quotes (turned into double quotes), and a table-driven runner for node behaviour over virtual time.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "base/err.h"
#include "base/value.h"
#include "graph/config.h"

// Resets base modules, the catalog (all native types, descriptors must be valid) and the runtime.
void graphEnvSetUp( void );

// Only the helpers' own state (problem list, forced inputs), for fixtures that set up the core themselves.
void graphEnvPrepare( void );

// Frees runtime and catalog and fails if memory blocks leaked since graphEnvSetUp.
void graphEnvTearDown( void );

// Copy of t_json with ' replaced by " (memAlloc'd).
char * graphEnvJson( const char * t_json );

// Parses and validates a configuration; returns the problem list (valid until the next call).
const problems_t * graphEnvValidate( const char * t_json );

// Loads a configuration and swaps it in with one tick; fails the test on any error. Returns the generation.
uint32_t graphEnvLoad( const char * t_json );

// Tries to load; returns the error and leaves the problems in graphEnvProblems().
err_t              graphEnvTryLoad( const char * t_json );
const problems_t * graphEnvProblems( void );

// Restarts the runtime (no state carried over, no overrides, tick 0) and loads a configuration with one node "n" of
// type t_type with the given params object ("{'op':'<'}" or NULL).
void graphEnvSingle( const char * t_type, const char * t_params );

// Forces input "node.port" to a JSON value ("5", "true", "'#FF0000'", "null") until changed; re-applied every tick.
void graphEnvSet( const char * t_port, const char * t_json );

// Runs t_ticks control ticks (10 ms each), re-applying the forced inputs.
void graphEnvTicks( uint32_t t_ticks );

// Current value of an output or input port "node.port" (inputs: the effective value the node reads).
value_t graphEnvValue( const char * t_port );

// Asserts a port value against a JSON expectation: number (±t_tol), true/false, "#RRGGBB" or text, null = invalid.
void graphEnvExpect( const char * t_port, const char * t_json, double t_tol, int t_line );
#define GRAPH_EXPECT( t_port, t_json ) graphEnvExpect( ( t_port ), ( t_json ), 1e-3, __LINE__ )

// One step of a table-driven node test: assignments "a=5 b=true" (node "n"), ticks to run, expectations "out=true".
typedef struct {
  const char * set;
  uint32_t     ticks;
  const char * expect;
} node_step_t;

// Runs steps against the single node "n" created by graphEnvSingle. t_name labels failures.
void graphEnvRun( const char * t_name, const node_step_t * t_steps, int t_count );
#define GRAPH_RUN( t_steps ) graphEnvRun( #t_steps, ( t_steps ), (int)( sizeof( t_steps ) / sizeof( t_steps[0] ) ) )
