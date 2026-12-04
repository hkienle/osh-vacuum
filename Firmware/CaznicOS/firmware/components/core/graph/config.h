// config.h – Configuration document (PLAN §4.7) → in-memory model with resolved node types and link endpoints.
// Parsing checks the `format` and count `limits` rules; everything else is validate.c. The JSON tree is kept (ui
// positions, unknown keys) so graph.get returns exactly what was loaded, plus live parameter changes.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/err.h"
#include "graph/catalog.h"

typedef struct {
  const char *            id;      // points into the JSON tree
  const char *            type;
  const cJSON *           json;    // the node object
  const cJSON *           params;  // its "params" object, NULL when absent
  const catalog_entry_t * entry;   // NULL when the type is not in the catalog
} cfg_node_t;

typedef struct {
  char    fromNode[kIdMax + 1];
  char    fromPort[kIdMax + 1];
  char    toNode[kIdMax + 1];
  char    toPort[kIdMax + 1];
  bool    wellFormed;  // both ends look like "<node>.<port>"
  int16_t from;        // node indices and port indices, -1 when unresolved
  int16_t fromOut;
  int16_t to;
  int16_t toIn;
} cfg_link_t;

typedef struct {
  const char * node;
  const char * param;
  const char * label;
} cfg_setting_t;

typedef struct {
  cJSON *         root;
  const char *    id;
  const char *    name;
  uint32_t        i2cSpeed;  // Hz
  int16_t         mux;       // address of a PCA9546 multiplexer, -1 = none
  cfg_node_t *    nodes;
  uint16_t        nodeCount;
  cfg_link_t *    links;
  uint16_t        linkCount;
  cfg_setting_t * settings;
  uint16_t        settingCount;
  bool            menuOn;       // "menu": false turns the device menu off (graph/menu.h)
  const char *    menuDisplay;  // "menu": {"display": "<node>"}; NULL = the first display
} config_t;

// Parses a document of t_len bytes. Returns NULL (with a `format` problem) when it is too large, not JSON or not an
// object; otherwise a model, possibly with `format` / `limits` problems added to t_problems.
config_t * configParse( const char * t_text, size_t t_len, problems_t * t_problems );

// Same from a parsed tree; takes ownership of t_root in every case.
config_t * configFromJson( cJSON * t_root, problems_t * t_problems );

// Deep copy (re-parses the tree; node types are resolved again against the current catalog).
config_t * configClone( const config_t * t_cfg );

void configFree( config_t * t_cfg );

// Index of a node by id, -1 if absent.
int configFindNode( const config_t * t_cfg, const char * t_id );

// Sets params[t_param] of node t_node in the JSON tree to a copy of t_value (graph.param keeps graph.get current).
void configSetParam( config_t * t_cfg, uint16_t t_node, const char * t_param, const cJSON * t_value );

// The document as compact JSON text (memAlloc; free with memFree). NULL if memory is short.
char * configPrint( const config_t * t_cfg );

// True if t_id matches [a-z0-9-]{1,32} (configuration ids double as file names).
bool configIdValid( const char * t_id );

// Splits a port reference "<node>.<port>" into t_node and t_port (kIdMax + 1 bytes each). False if malformed.
bool configSplitRef( const char * t_ref, char * t_node, char * t_port );
