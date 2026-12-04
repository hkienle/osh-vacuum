// configs.h – Stored configurations and the active one (PLAN §3.6, §6.3 "Configurations"): list, read, write,
// activate, save (Apply), revert, rename, delete; the preview state of the running graph and its revert after the
// controlling app is gone for 10 s (PLAN §3.8d); the boot load with its fallbacks (PLAN §3.7 step 8).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/err.h"
#include "cJSON.h"

enum { kPreviewGraceMs = 10000 };  // an unsaved preview survives a lost link this long

#define kBuiltinConfigId "default"

// Forgets the state; reads the list of stored configurations.
void configsInit( void );

// Boot: runs the stored active configuration (or `default`); on failure the built-in default, then an empty graph.
// In safe mode only the empty graph. Problems end up in the boot note.
void configsBoot( bool t_safeMode );

// The built-in default configuration, else an empty graph; t_why (may be NULL) becomes the boot note. ERR_OK if the
// default loaded.
err_t configsLoadFallback( const char * t_why );

const char * configsActive( void );  // id of the active configuration, "" when none (safe mode)
bool         configsPreview( void );  // the running graph is not the stored active configuration
void         configsSetPreview( bool t_on );

// A session ended; with t_revertSoon an unsaved preview reverts after kPreviewGraceMs unless a controlling session
// comes back (configsSessionBack).
void configsSessionLost( bool t_revertSoon );
void configsSessionBack( void );

// Link task: runs a due revert.
void configsStep( void );

// cfg.list result {active, items:[{id, name, note, size, crc, builtin}]} kept within t_budget bytes.
cJSON * configsListJson( size_t t_budget );

// Compiles the running document again (after a driver it uses was replaced); preview and active id stay. The old
// graph keeps running when the new compile fails (problems).
err_t configsReload( const char * t_by, problems_t * t_problems, uint32_t * t_gen );

// Text of a configuration: the stored file, or the built-in default. memAlloc block (terminated) for the caller.
err_t configsReadText( const char * t_id, char ** t_text, size_t * t_len );

// Parses and validates a document without running it. ERR_INVALID_GRAPH when t_problems holds errors.
err_t configsCheck( const char * t_text, size_t t_len, problems_t * t_problems );

// cfg.write: validates, stores under the document's id; with t_activate it then runs it (stored first, so a failed
// start leaves the document stored but not active). *t_gen is the new generation when activated (else 0). t_msg
// explains storage refusals. The configuration's set values are checked against the new document (setvalsKeep); a
// new configuration that is activated at once starts with the set values that ran. *t_dropped lists those that no
// longer fit (a new array the caller frees) or is NULL.
err_t configsWrite( const char * t_text, size_t t_len, bool t_activate, problems_t * t_problems, uint32_t * t_gen,
                    cJSON ** t_dropped, char * t_msg, size_t t_size );

// cfg.activate: runs a stored (or the built-in) configuration and makes it active.
err_t configsActivate( const char * t_id, problems_t * t_problems, uint32_t * t_gen );

// cfg.save (Apply): stores the running graph as t_id (NULL = the active id) with name t_name (NULL = keep), makes it
// active and ends the preview. The set values move with it (setvalsKeep); *t_dropped lists those that no longer fit
// (a new array the caller frees) or is NULL.
err_t configsSave( const char * t_id, const char * t_name, uint32_t * t_gen, cJSON ** t_dropped, char * t_msg,
                   size_t t_size );

// cfg.revert: discards the preview and runs the stored active configuration again.
err_t configsRevert( problems_t * t_problems, uint32_t * t_gen );

err_t configsRename( const char * t_id, const char * t_name, const char * t_newId, char * t_msg, size_t t_size );
err_t configsDelete( const char * t_id, char * t_msg, size_t t_size );
