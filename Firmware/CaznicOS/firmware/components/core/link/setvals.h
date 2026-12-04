// setvals.h – Loads and stores the layers of graph/layers.h (proposal §5, PLAN §3.6) and answers values.* and hw.*:
//
// - /sys/hardware.json: the hardware profile, {"<type>.<param>": value}.
// - /sys/remember.json: the values Remember and Timer keep, {"<config>.<node>": value} (services/remember.h).
// - /cfg/<id>.values.json: the set values of configuration <id>, {"<node>.<param>": value}. Set values belong to a
//   configuration: activating another one loads its own; Apply (cfg.save) keeps those that still fit and drops the
//   rest; a preview runs with the set values of the active configuration. values.set, values.reset and the device menu
//   change them in RAM at once; the file follows kValuesWriteMs after the last change (a slider drag writes once),
//   and at once before another configuration's values load, a rename, sleep and a reset.
//
// Link task only (boot excepted).
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "cJSON.h"

enum {
  kValuesWriteMs    = 1000,   // set values are written this long after their last change …
  kValuesWriteMaxMs = 10000,  // … and at the latest this long after the first change not stored (also the retry)
};

// Loads the hardware profile (boot, after the file system is mounted and before a configuration starts).
void setvalsInit( void );

// Loads the set values of configuration t_id ("" = none) before its graph is compiled.
void setvalsUse( const char * t_id );

// The configuration whose set values are loaded ("" when none).
const char * setvalsOwner( void );

// Moves the hardware values of a configuration document into the profile (when the profile has none for that
// parameter) and removes those equal to the profile. A differing value stays: it overrides the profile for this
// configuration. True if the document changed. *t_profile is the new profile when it grows (a new object), else
// NULL: nothing changes until setvalsCommitHardware, so a document that is refused changes nothing.
bool setvalsMigrate( cJSON * t_root, cJSON ** t_profile );

// Makes t_profile (ownership taken; NULL does nothing) the hardware profile and stores it.
void setvalsCommitHardware( cJSON * t_profile );

// After document t_text was stored as configuration t_id: keeps the set values that still belong to a pinned,
// settable parameter and fit it (except those equal to the stored value) and stores them for t_id. They come from
// those that run when t_id owns them or with t_running (Apply of the running graph, save as), else from t_id's own
// file. With t_load they are loaded for t_id at once (else setvalsUse loads them when t_id starts).
// Returns the keys dropped because they no longer fit or their setting is gone (a new array), or NULL when none.
cJSON * setvalsKeep( const char * t_text, size_t t_len, const char * t_id, bool t_running, bool t_load );

// A configuration was renamed to another id, or deleted: its set values follow, or go.
void setvalsRename( const char * t_from, const char * t_to );
void setvalsDelete( const char * t_id );

// Link task, every step: stores and applies the values the device menu confirmed (graph/menu.h), and stores the
// values Remember and Timer keep (services/remember.h, /sys/remember.json) at most every 10 s while they changed.
void setvalsStep( void );

// Stores the set values and the kept values now, if they changed (before sleep or a reboot).
void setvalsFlush( void );

// Factory reset: from now on nothing is written (set values, kept values, hardware profile) until the reboot.
void setvalsFreeze( void );

// The commands values.get, values.set, values.reset, hw.get and hw.set are g_cmdValues (link/cmds.h).
