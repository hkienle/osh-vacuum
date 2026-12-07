// layers.h – Parameter values that do not come from the configuration document (proposal §5, PLAN §4.7):
//
// - The hardware profile: device-wide values of parameters marked "hardware" in their descriptor (the motor's signal,
//   the LED count, the battery's cells …), keyed "<type>.<param>". A configuration that carries such a value
//   overrides the profile; one that does not takes the profile's value, or the default.
// - Set values: what a person changed while using the vacuum (Settings, dashboard, device menu), keyed
//   "<node>.<param>", for the configuration that runs. A set value replaces the configuration's value of a settable
//   parameter (live, not hardware, not expr) that the configuration being compiled pins in `settings`, and never
//   changes the document. A set value that does not fit the parameter, or whose parameter is not pinned (a pin that
//   only a dropped preview had), is ignored: the document's value runs.
//
// link/setvals.c loads and stores both; compile.c and validate.c read them through layersParam. Link task only.
#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "cJSON.h"
#include "caznic/limits.h"
#include "graph/config.h"
#include "graph/node.h"

// Empties both layers.
void layersInit( void );

// Frees both layers (tests and tools at exit; the next use starts empty).
void layersShutdown( void );

// Replaces the hardware profile with t_profile (an object; ownership taken; NULL = empty).
void          layersSetHardware( cJSON * t_profile );
const cJSON * layersHardware( void );  // never NULL

// Replaces the set values with t_values (an object; ownership taken; NULL = empty).
void          layersSetValues( cJSON * t_values );
const cJSON * layersValues( void );  // never NULL

// The profile's value of parameter t_param of node type t_type, or the set value of t_node.t_param; NULL if none.
const cJSON * layersHardwareValue( const char * t_type, const char * t_param );
const cJSON * layersSetValue( const char * t_node, const char * t_param );

// True if a set value may replace this parameter: it changes live (no rebuild), is no hardware fact and no expression.
bool layersSettable( const param_desc_t * t_d );

// True if configuration t_cfg pins parameter t_param of node t_node in its `settings`.
bool layersPinned( const config_t * t_cfg, const char * t_node, const char * t_param );

// The value a node's parameter runs with: a fitting set value (with t_setValues, settable parameters only; the caller
// passes whether the configuration pins it, see layersPinned), else the document's value, else the hardware
// profile's (hardware parameters only), else the default. False with a reason when the document's value (or the
// default) is invalid, as paramFromConfig.
bool layersParam( const cfg_node_t * t_n, const param_desc_t * t_d, bool t_setValues, param_val_t * t_out, char * t_why,
                  size_t t_whyLen );

// "<a>.<b>" into t_out (kLayerKeyMax bytes: a node type or id, a dot, a parameter id). False if it does not fit.
enum { kLayerKeyMax = kTypeMax + 1 + 32 + 1 };
bool layersKey( char * t_out, const char * t_a, const char * t_b );
