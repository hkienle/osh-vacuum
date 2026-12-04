// tool.h – Shared parts of caznic-tool, the host CLI around the portable core (PLAN §3.2, §10.1): start-up of the
// core modules and file helpers. Each sub-command lives in its own file and has the signature of tool_cmd_fn.
#pragma once

#include <stdbool.h>
#include <stddef.h>

// Exit codes of every sub-command.
enum { kToolOk = 0, kToolFailed = 1, kToolUsage = 2 };

typedef int ( *tool_cmd_fn )( int t_argc, char ** t_argv );  // t_argv[0] is the sub-command name

// Starts the base modules on the host board and fills the catalog (native node types and bundled drivers).
// Returns false and prints the reason if a built-in descriptor is invalid.
bool toolInit( void );

// Frees what toolInit set up.
void toolShutdown( void );

// Reads a whole file into a memAlloc block (NUL-terminated). Prints an error and returns NULL on failure.
char * toolReadFile( const char * t_path, size_t * t_len );

// True if t_argv contains the flag t_flag ("--json"); the flag is removed from the list (t_argc adjusted).
bool toolTakeFlag( int * t_argc, char ** t_argv, const char * t_flag );

// Sub-commands.
int toolCheckConfig( int t_argc, char ** t_argv );  // check-config [--json] <file>...
int toolCatalog( int t_argc, char ** t_argv );      // catalog [--md]
int toolCheckDriver( int t_argc, char ** t_argv );  // check-driver [--json] <file>...
int toolRun( int t_argc, char ** t_argv );          // run [--tcp <port>] [--fs <dir>] [--fast]
int toolPkg( int t_argc, char ** t_argv );          // driver check|test|build <dir> (code packages, M23)
