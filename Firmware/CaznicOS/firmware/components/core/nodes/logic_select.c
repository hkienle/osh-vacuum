// logic_select.c – The switch family (PLAN §4.5): Switch (numbers), Color switch and Text switch.
// `cond ? a : b`; only the selected value must be valid; an invalid condition gives an invalid result.
#include "nodes/nodes.h"

enum { IN_COND, IN_A, IN_B };
enum { OUT_OUT };

static const char kSelectDescriptor[] = CZ_JSON( {
  "name": "Switch",
  "category": "logic",
  "summary": "Chooses between two numbers: A while the condition is on, otherwise B.",
  "search": [ "switch", "umschalter", "select", "choose", "if", "wenn", "else", "sonst", "either" ],
  "inputs": [
    { "id": "cond", "name": "Condition", "type": "bool" },
    { "id": "a", "name": "A (on)", "type": "num", "param": "a" },
    { "id": "b", "name": "B (off)", "type": "num", "param": "b" }
  ],
  "outputs": [ { "id": "out", "name": "Out", "type": "num" } ],
  "params": [
    { "id": "a", "name": "A (on)", "type": "num", "default": 100 },
    { "id": "b", "name": "B (off)", "type": "num", "default": 0 }
  ]
} );

static const char kColorDescriptor[] = CZ_JSON( {
  "name": "Color switch",
  "category": "color_text",
  "summary": "Chooses between two colors: A while the condition is on, otherwise B.",
  "search": [ "switch", "umschalter", "select", "choose", "if", "wenn", "else", "sonst", "color", "farbe" ],
  "inputs": [
    { "id": "cond", "name": "Condition", "type": "bool" },
    { "id": "a", "name": "A (on)", "type": "color", "param": "a" },
    { "id": "b", "name": "B (off)", "type": "color", "param": "b" }
  ],
  "outputs": [ { "id": "color", "name": "Color", "type": "color", "widget": "color" } ],
  "params": [
    { "id": "a", "name": "A (on)", "type": "color", "default": "#FF5A00" },
    { "id": "b", "name": "B (off)", "type": "color", "default": "#000000" }
  ]
} );

static const char kTextDescriptor[] = CZ_JSON( {
  "name": "Text switch",
  "category": "color_text",
  "summary": "Chooses between two texts: A while the condition is on, otherwise B.",
  "search": [ "switch", "umschalter", "select", "choose", "if", "wenn", "else", "sonst", "text" ],
  "inputs": [ { "id": "cond", "name": "Condition", "type": "bool" } ],
  "outputs": [ { "id": "text", "name": "Text", "type": "text" } ],
  "params": [
    { "id": "a", "name": "A (on)", "type": "text", "default": "ON" },
    { "id": "b", "name": "B (off)", "type": "text", "default": "OFF" }
  ]
} );

// Number and color: forwards the selected input (with its validity).
static void selectTick( node_ctx_t * t_n ) {

  if ( !inValid( t_n, IN_COND ) ) {

    outInvalid( t_n, OUT_OUT );
    return;
  }
  outValue( t_n, OUT_OUT, nodeIn( t_n, inBool( t_n, IN_COND ) ? IN_A : IN_B ) );
}

static void selectTextTick( node_ctx_t * t_n ) {

  if ( !inValid( t_n, IN_COND ) ) {

    outInvalid( t_n, OUT_OUT );
    return;
  }
  outText( t_n, OUT_OUT, paramStr( t_n, inBool( t_n, IN_COND ) ? "a" : "b" ) );
}

const node_type_t g_node_select = {
  .type       = "select",
  .rev        = 1,
  .descriptor = kSelectDescriptor,
  .tick       = selectTick,
};

const node_type_t g_node_select_color = {
  .type       = "select_color",
  .rev        = 1,
  .descriptor = kColorDescriptor,
  .tick       = selectTick,
};

const node_type_t g_node_select_text = {
  .type       = "select_text",
  .rev        = 1,
  .descriptor = kTextDescriptor,
  .tick       = selectTextTick,
};
