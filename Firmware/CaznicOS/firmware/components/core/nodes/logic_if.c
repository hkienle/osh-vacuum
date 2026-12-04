// logic_if.c – If / else if (proposal §4.2): up to four conditions, each with a value, and a value for "otherwise".
// The first condition that is on gives its value; an invalid condition counts as off. Numbers, colours and texts.
// Only the chosen value must be valid; `which` tells the condition that won (0: otherwise).
#include <math.h>

#include "nodes/nodes.h"

enum { kIfMax = 4, IN_ELSE = 2 * kIfMax };  // inputs: c1, v1, c2, v2, … c4, v4, else
enum { OUT_OUT, OUT_WHICH };

static const char kNumDescriptor[] = CZ_JSON( {
  "name": "If / else if",
  "category": "logic",
  "summary": "Up to four conditions, each with a number: the first condition that is on gives its number, otherwise the last one.",
  "search": [ "if", "wenn", "else", "sonst", "then", "dann", "condition", "bedingung", "priority", "switch" ],
  "inputs": [
    { "id": "c1", "name": "If 1", "type": "bool" },
    { "id": "v1", "name": "Then 1", "type": "num", "param": "v1" },
    { "id": "c2", "name": "If 2", "type": "bool", "show_if": { "param": "count", "is": [ 2, 3, 4 ] } },
    { "id": "v2", "name": "Then 2", "type": "num", "param": "v2", "show_if": { "param": "count", "is": [ 2, 3, 4 ] } },
    { "id": "c3", "name": "If 3", "type": "bool", "show_if": { "param": "count", "is": [ 3, 4 ] } },
    { "id": "v3", "name": "Then 3", "type": "num", "param": "v3", "show_if": { "param": "count", "is": [ 3, 4 ] } },
    { "id": "c4", "name": "If 4", "type": "bool", "show_if": { "param": "count", "is": [ 4 ] } },
    { "id": "v4", "name": "Then 4", "type": "num", "param": "v4", "show_if": { "param": "count", "is": [ 4 ] } },
    { "id": "else", "name": "Otherwise", "type": "num", "param": "else" }
  ],
  "outputs": [
    { "id": "out", "name": "Out", "type": "num" },
    { "id": "which", "name": "Which", "type": "num", "expert": true, "info": "1–4: the condition that gave the value; 0: Otherwise." }
  ],
  "params": [
    { "id": "count", "name": "Conditions", "type": "num", "default": 2, "min": 1, "max": 4, "step": 1, "info": "How many conditions are checked, in order." },
    { "id": "v1", "name": "Then 1", "type": "num", "default": 100 },
    { "id": "v2", "name": "Then 2", "type": "num", "default": 60, "show_if": { "param": "count", "is": [ 2, 3, 4 ] } },
    { "id": "v3", "name": "Then 3", "type": "num", "default": 30, "show_if": { "param": "count", "is": [ 3, 4 ] } },
    { "id": "v4", "name": "Then 4", "type": "num", "default": 10, "show_if": { "param": "count", "is": [ 4 ] } },
    { "id": "else", "name": "Otherwise", "type": "num", "default": 0 }
  ]
} );

static const char kColorDescriptor[] = CZ_JSON( {
  "name": "Color if / else if",
  "category": "color_text",
  "summary": "Up to four conditions, each with a color: the first condition that is on gives its color, otherwise the last one.",
  "search": [ "if", "wenn", "else", "sonst", "then", "dann", "condition", "bedingung", "priority", "color" ],
  "inputs": [
    { "id": "c1", "name": "If 1", "type": "bool" },
    { "id": "v1", "name": "Then 1", "type": "color", "param": "v1" },
    { "id": "c2", "name": "If 2", "type": "bool", "show_if": { "param": "count", "is": [ 2, 3, 4 ] } },
    { "id": "v2", "name": "Then 2", "type": "color", "param": "v2", "show_if": { "param": "count", "is": [ 2, 3, 4 ] } },
    { "id": "c3", "name": "If 3", "type": "bool", "show_if": { "param": "count", "is": [ 3, 4 ] } },
    { "id": "v3", "name": "Then 3", "type": "color", "param": "v3", "show_if": { "param": "count", "is": [ 3, 4 ] } },
    { "id": "c4", "name": "If 4", "type": "bool", "show_if": { "param": "count", "is": [ 4 ] } },
    { "id": "v4", "name": "Then 4", "type": "color", "param": "v4", "show_if": { "param": "count", "is": [ 4 ] } },
    { "id": "else", "name": "Otherwise", "type": "color", "param": "else" }
  ],
  "outputs": [
    { "id": "color", "name": "Color", "type": "color", "widget": "color" },
    { "id": "which", "name": "Which", "type": "num", "expert": true, "info": "1–4: the condition that gave the value; 0: Otherwise." }
  ],
  "params": [
    { "id": "count", "name": "Conditions", "type": "num", "default": 2, "min": 1, "max": 4, "step": 1, "info": "How many conditions are checked, in order." },
    { "id": "v1", "name": "Then 1", "type": "color", "default": "#FF0000" },
    { "id": "v2", "name": "Then 2", "type": "color", "default": "#FF5A00", "show_if": { "param": "count", "is": [ 2, 3, 4 ] } },
    { "id": "v3", "name": "Then 3", "type": "color", "default": "#FFD000", "show_if": { "param": "count", "is": [ 3, 4 ] } },
    { "id": "v4", "name": "Then 4", "type": "color", "default": "#00A0FF", "show_if": { "param": "count", "is": [ 4 ] } },
    { "id": "else", "name": "Otherwise", "type": "color", "default": "#000000" }
  ]
} );

static const char kTextDescriptor[] = CZ_JSON( {
  "name": "Text if / else if",
  "category": "color_text",
  "summary": "Up to four conditions, each with a text: the first condition that is on gives its text, otherwise the last one.",
  "search": [ "if", "wenn", "else", "sonst", "then", "dann", "condition", "bedingung", "priority", "text" ],
  "inputs": [
    { "id": "c1", "name": "If 1", "type": "bool" },
    { "id": "v1", "name": "Then 1", "type": "text", "param": "v1" },
    { "id": "c2", "name": "If 2", "type": "bool", "show_if": { "param": "count", "is": [ 2, 3, 4 ] } },
    { "id": "v2", "name": "Then 2", "type": "text", "param": "v2", "show_if": { "param": "count", "is": [ 2, 3, 4 ] } },
    { "id": "c3", "name": "If 3", "type": "bool", "show_if": { "param": "count", "is": [ 3, 4 ] } },
    { "id": "v3", "name": "Then 3", "type": "text", "param": "v3", "show_if": { "param": "count", "is": [ 3, 4 ] } },
    { "id": "c4", "name": "If 4", "type": "bool", "show_if": { "param": "count", "is": [ 4 ] } },
    { "id": "v4", "name": "Then 4", "type": "text", "param": "v4", "show_if": { "param": "count", "is": [ 4 ] } },
    { "id": "else", "name": "Otherwise", "type": "text", "param": "else" }
  ],
  "outputs": [
    { "id": "text", "name": "Text", "type": "text" },
    { "id": "which", "name": "Which", "type": "num", "expert": true, "info": "1–4: the condition that gave the value; 0: Otherwise." }
  ],
  "params": [
    { "id": "count", "name": "Conditions", "type": "num", "default": 2, "min": 1, "max": 4, "step": 1, "info": "How many conditions are checked, in order." },
    { "id": "v1", "name": "Then 1", "type": "text", "default": "HOT" },
    { "id": "v2", "name": "Then 2", "type": "text", "default": "LOW", "show_if": { "param": "count", "is": [ 2, 3, 4 ] } },
    { "id": "v3", "name": "Then 3", "type": "text", "default": "TURBO", "show_if": { "param": "count", "is": [ 3, 4 ] } },
    { "id": "v4", "name": "Then 4", "type": "text", "default": "ECO", "show_if": { "param": "count", "is": [ 4 ] } },
    { "id": "else", "name": "Otherwise", "type": "text", "default": "OK" }
  ]
} );

static void ifTick( node_ctx_t * t_n ) {

  float count = nodeClamp( roundf( paramNum( t_n, "count" ) ), 1, kIfMax );
  for ( int k = 0; k < (int)count; ++k ) {

    if ( inBool( t_n, (uint8_t)( 2 * k ) ) ) {

      outValue( t_n, OUT_OUT, nodeIn( t_n, (uint8_t)( 2 * k + 1 ) ) );
      outNum( t_n, OUT_WHICH, (float)( k + 1 ) );
      return;
    }
  }
  outValue( t_n, OUT_OUT, nodeIn( t_n, IN_ELSE ) );
  outNum( t_n, OUT_WHICH, 0 );
}

const node_type_t g_node_if_num = {
  .type       = "if_num",
  .rev        = 1,
  .descriptor = kNumDescriptor,
  .tick       = ifTick,
};

const node_type_t g_node_if_color = {
  .type       = "if_color",
  .rev        = 1,
  .descriptor = kColorDescriptor,
  .tick       = ifTick,
};

const node_type_t g_node_if_text = {
  .type       = "if_text",
  .rev        = 1,
  .descriptor = kTextDescriptor,
  .tick       = ifTick,
};
