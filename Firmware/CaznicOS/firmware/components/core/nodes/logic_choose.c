// logic_choose.c – Choose by number (proposal §4.2): an index 0–7 picks one of up to eight values (numbers, colours,
// texts). The index is rounded and limited to the values in use; an invalid index gives an invalid result.
#include <math.h>

#include "nodes/nodes.h"

enum { kChooseMax = 8, IN_INDEX = 0 };  // inputs: index, v0 … v7
enum { OUT_OUT };

static const char kNumDescriptor[] = CZ_JSON( {
  "name": "Choose by number",
  "category": "logic",
  "summary": "A number 0–7 picks one of up to eight numbers, e.g. a mode or a stage.",
  "search": [ "choose", "select", "auswahl", "mode", "modus", "index", "case", "switch", "lookup", "table" ],
  "inputs": [
    { "id": "index", "name": "Number", "type": "num", "info": "0 picks the first value, 1 the second, …" },
    { "id": "v0", "name": "For 0", "type": "num", "param": "v0" },
    { "id": "v1", "name": "For 1", "type": "num", "param": "v1" },
    { "id": "v2", "name": "For 2", "type": "num", "param": "v2", "show_if": { "param": "count", "is": [ 3, 4, 5, 6, 7, 8 ] } },
    { "id": "v3", "name": "For 3", "type": "num", "param": "v3", "show_if": { "param": "count", "is": [ 4, 5, 6, 7, 8 ] } },
    { "id": "v4", "name": "For 4", "type": "num", "param": "v4", "show_if": { "param": "count", "is": [ 5, 6, 7, 8 ] } },
    { "id": "v5", "name": "For 5", "type": "num", "param": "v5", "show_if": { "param": "count", "is": [ 6, 7, 8 ] } },
    { "id": "v6", "name": "For 6", "type": "num", "param": "v6", "show_if": { "param": "count", "is": [ 7, 8 ] } },
    { "id": "v7", "name": "For 7", "type": "num", "param": "v7", "show_if": { "param": "count", "is": [ 8 ] } }
  ],
  "outputs": [
    { "id": "out", "name": "Out", "type": "num" }
  ],
  "params": [
    { "id": "count", "name": "Values", "type": "num", "default": 3, "min": 2, "max": 8, "step": 1 },
    { "id": "v0", "name": "For 0", "type": "num", "default": 0 },
    { "id": "v1", "name": "For 1", "type": "num", "default": 30 },
    { "id": "v2", "name": "For 2", "type": "num", "default": 60, "show_if": { "param": "count", "is": [ 3, 4, 5, 6, 7, 8 ] } },
    { "id": "v3", "name": "For 3", "type": "num", "default": 100, "show_if": { "param": "count", "is": [ 4, 5, 6, 7, 8 ] } },
    { "id": "v4", "name": "For 4", "type": "num", "default": 0, "show_if": { "param": "count", "is": [ 5, 6, 7, 8 ] } },
    { "id": "v5", "name": "For 5", "type": "num", "default": 0, "show_if": { "param": "count", "is": [ 6, 7, 8 ] } },
    { "id": "v6", "name": "For 6", "type": "num", "default": 0, "show_if": { "param": "count", "is": [ 7, 8 ] } },
    { "id": "v7", "name": "For 7", "type": "num", "default": 0, "show_if": { "param": "count", "is": [ 8 ] } }
  ]
} );

static const char kColorDescriptor[] = CZ_JSON( {
  "name": "Choose color by number",
  "category": "color_text",
  "summary": "A number 0–7 picks one of up to eight colors, e.g. a mode or a stage.",
  "search": [ "choose", "select", "auswahl", "mode", "modus", "index", "case", "switch", "lookup", "table", "color" ],
  "inputs": [
    { "id": "index", "name": "Number", "type": "num", "info": "0 picks the first value, 1 the second, …" },
    { "id": "v0", "name": "For 0", "type": "color", "param": "v0" },
    { "id": "v1", "name": "For 1", "type": "color", "param": "v1" },
    { "id": "v2", "name": "For 2", "type": "color", "param": "v2", "show_if": { "param": "count", "is": [ 3, 4, 5, 6, 7, 8 ] } },
    { "id": "v3", "name": "For 3", "type": "color", "param": "v3", "show_if": { "param": "count", "is": [ 4, 5, 6, 7, 8 ] } },
    { "id": "v4", "name": "For 4", "type": "color", "param": "v4", "show_if": { "param": "count", "is": [ 5, 6, 7, 8 ] } },
    { "id": "v5", "name": "For 5", "type": "color", "param": "v5", "show_if": { "param": "count", "is": [ 6, 7, 8 ] } },
    { "id": "v6", "name": "For 6", "type": "color", "param": "v6", "show_if": { "param": "count", "is": [ 7, 8 ] } },
    { "id": "v7", "name": "For 7", "type": "color", "param": "v7", "show_if": { "param": "count", "is": [ 8 ] } }
  ],
  "outputs": [
    { "id": "color", "name": "Color", "type": "color", "widget": "color" }
  ],
  "params": [
    { "id": "count", "name": "Values", "type": "num", "default": 3, "min": 2, "max": 8, "step": 1 },
    { "id": "v0", "name": "For 0", "type": "color", "default": "#00A0FF" },
    { "id": "v1", "name": "For 1", "type": "color", "default": "#FF5A00" },
    { "id": "v2", "name": "For 2", "type": "color", "default": "#FF0000", "show_if": { "param": "count", "is": [ 3, 4, 5, 6, 7, 8 ] } },
    { "id": "v3", "name": "For 3", "type": "color", "default": "#00C853", "show_if": { "param": "count", "is": [ 4, 5, 6, 7, 8 ] } },
    { "id": "v4", "name": "For 4", "type": "color", "default": "#FFFFFF", "show_if": { "param": "count", "is": [ 5, 6, 7, 8 ] } },
    { "id": "v5", "name": "For 5", "type": "color", "default": "#FFD000", "show_if": { "param": "count", "is": [ 6, 7, 8 ] } },
    { "id": "v6", "name": "For 6", "type": "color", "default": "#A000FF", "show_if": { "param": "count", "is": [ 7, 8 ] } },
    { "id": "v7", "name": "For 7", "type": "color", "default": "#000000", "show_if": { "param": "count", "is": [ 8 ] } }
  ]
} );

static const char kTextDescriptor[] = CZ_JSON( {
  "name": "Choose text by number",
  "category": "color_text",
  "summary": "A number 0–7 picks one of up to eight texts, e.g. a mode or a stage.",
  "search": [ "choose", "select", "auswahl", "mode", "modus", "index", "case", "switch", "lookup", "table", "text" ],
  "inputs": [
    { "id": "index", "name": "Number", "type": "num", "info": "0 picks the first value, 1 the second, …" },
    { "id": "v0", "name": "For 0", "type": "text", "param": "v0" },
    { "id": "v1", "name": "For 1", "type": "text", "param": "v1" },
    { "id": "v2", "name": "For 2", "type": "text", "param": "v2", "show_if": { "param": "count", "is": [ 3, 4, 5, 6, 7, 8 ] } },
    { "id": "v3", "name": "For 3", "type": "text", "param": "v3", "show_if": { "param": "count", "is": [ 4, 5, 6, 7, 8 ] } },
    { "id": "v4", "name": "For 4", "type": "text", "param": "v4", "show_if": { "param": "count", "is": [ 5, 6, 7, 8 ] } },
    { "id": "v5", "name": "For 5", "type": "text", "param": "v5", "show_if": { "param": "count", "is": [ 6, 7, 8 ] } },
    { "id": "v6", "name": "For 6", "type": "text", "param": "v6", "show_if": { "param": "count", "is": [ 7, 8 ] } },
    { "id": "v7", "name": "For 7", "type": "text", "param": "v7", "show_if": { "param": "count", "is": [ 8 ] } }
  ],
  "outputs": [
    { "id": "text", "name": "Text", "type": "text" }
  ],
  "params": [
    { "id": "count", "name": "Values", "type": "num", "default": 3, "min": 2, "max": 8, "step": 1 },
    { "id": "v0", "name": "For 0", "type": "text", "default": "ECO" },
    { "id": "v1", "name": "For 1", "type": "text", "default": "NORMAL" },
    { "id": "v2", "name": "For 2", "type": "text", "default": "TURBO", "show_if": { "param": "count", "is": [ 3, 4, 5, 6, 7, 8 ] } },
    { "id": "v3", "name": "For 3", "type": "text", "default": "MAX", "show_if": { "param": "count", "is": [ 4, 5, 6, 7, 8 ] } },
    { "id": "v4", "name": "For 4", "type": "text", "default": "", "show_if": { "param": "count", "is": [ 5, 6, 7, 8 ] } },
    { "id": "v5", "name": "For 5", "type": "text", "default": "", "show_if": { "param": "count", "is": [ 6, 7, 8 ] } },
    { "id": "v6", "name": "For 6", "type": "text", "default": "", "show_if": { "param": "count", "is": [ 7, 8 ] } },
    { "id": "v7", "name": "For 7", "type": "text", "default": "", "show_if": { "param": "count", "is": [ 8 ] } }
  ]
} );

static void chooseTick( node_ctx_t * t_n ) {

  float index = inNum( t_n, IN_INDEX );
  if ( isnan( index ) ) {

    outInvalid( t_n, OUT_OUT );
    return;
  }
  float count = nodeClamp( roundf( paramNum( t_n, "count" ) ), 2, kChooseMax );
  int   k     = (int)nodeClamp( roundf( index ), 0, count - 1 );
  outValue( t_n, OUT_OUT, nodeIn( t_n, (uint8_t)( 1 + k ) ) );
}

const node_type_t g_node_choose_num = {
  .type       = "choose_num",
  .rev        = 1,
  .descriptor = kNumDescriptor,
  .tick       = chooseTick,
};

const node_type_t g_node_choose_color = {
  .type       = "choose_color",
  .rev        = 1,
  .descriptor = kColorDescriptor,
  .tick       = chooseTick,
};

const node_type_t g_node_choose_text = {
  .type       = "choose_text",
  .rev        = 1,
  .descriptor = kTextDescriptor,
  .tick       = chooseTick,
};
