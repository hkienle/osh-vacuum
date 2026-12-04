// remember.h – Values kept through power-off for the Remember and Timer blocks (proposal §4.2): a small table in RAM
// keyed by configuration and node, loaded once at boot. The link task stores it at most every kRememberEveryMs while
// it changed, and before sleep or a reboot (link/setvals.c), in /sys/remember.json as {"<config>.<node>": value}.
//
// A node passes the id of its own configuration (node_ctx_t.cfgId): while another configuration starts, the nodes
// of the old one still write to their own entries.
//
// Control task (node init and tick) and link task, both under the runtime lock.
#pragma once

#include <stdbool.h>

#include "cJSON.h"

enum {
  kRememberMax     = 32,     // entries over all configurations
  kRememberEveryMs = 10000,  // the file is written at most this often
};

// Empty, nothing to store (boot, tests).
void rememberInit( void );

// Replaces the table with the stored object (boot); not marked as changed. Entries that are no number are skipped.
void rememberLoad( const cJSON * t_stored );

// The value node t_node of configuration t_cfg keeps. False when there is none.
bool rememberGet( const char * t_cfg, const char * t_node, float * t_out );

// Keeps t_v for the node; marks the table changed when the value differs. False when the table is full (the node
// reports it: nothing is kept for it).
bool rememberPut( const char * t_cfg, const char * t_node, float t_v );

// A configuration was renamed or deleted (t_to NULL): its entries follow, or go. Entries already under t_to go.
void rememberRename( const char * t_from, const char * t_to );

// Drops every entry for which t_keep( configuration, node, t_ctx ) is false: entries of nodes that left a stored
// configuration and of previews that were never stored (link/configs.c), so the table does not fill up.
void rememberPrune( bool ( *t_keep )( const char * t_cfg, const char * t_node, void * t_ctx ), void * t_ctx );

// True while there are changes that are not stored.
bool rememberChanged( void );

// The table as the object to store; clears the changed mark. NULL when out of memory.
cJSON * rememberTake( void );

// The table taken last could not be stored: marked changed again, so the next store tries again.
void rememberUnstored( void );

// Factory reset: from now on nothing counts as changed, so nothing is written back into the erased storage until the
// reboot (rememberInit ends it).
void rememberFreeze( void );
