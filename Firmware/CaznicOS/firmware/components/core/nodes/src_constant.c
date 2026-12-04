// src_constant.c – The constant family (PLAN §4.5 Constants): a number, an on/off value, a color or a text set as a
// parameter, typically pinned to the Settings tab.
#include "nodes/nodes.h"

enum { OUT_OUT };

static const char kNumDescriptor[] = CZ_JSON( {
  "name": "Number",
  "category": "constant",
  "summary": "A fixed number you can change in the settings.",
  "search": [ "number", "zahl", "constant", "konstante", "value", "wert", "fixed" ],
  "outputs": [ { "id": "out", "name": "Value", "type": "num" } ],
  "params": [
    { "id": "value", "name": "Value", "type": "num", "default": 0, "setting": true },
    { "id": "unit", "name": "Unit label", "type": "text", "default": "", "max_len": 8, "info": "Shown next to the value; does not change it." }
  ]
} );

static const char kBoolDescriptor[] = CZ_JSON( {
  "name": "On/Off",
  "category": "constant",
  "summary": "A fixed on/off value you can change in the settings.",
  "search": [ "on off", "an aus", "constant", "konstante", "bool", "flag", "variable", "true", "false" ],
  "outputs": [ { "id": "out", "name": "Value", "type": "bool" } ],
  "params": [ { "id": "value", "name": "On", "type": "bool", "default": false, "setting": true } ]
} );

static const char kColorDescriptor[] = CZ_JSON( {
  "name": "Color",
  "category": "constant",
  "summary": "A fixed color you can change in the settings.",
  "search": [ "color", "farbe", "constant", "konstante", "rgb", "hex" ],
  "outputs": [ { "id": "out", "name": "Color", "type": "color", "widget": "color" } ],
  "params": [ { "id": "value", "name": "Color", "type": "color", "default": "#FF5A00", "setting": true } ]
} );

static const char kTextDescriptor[] = CZ_JSON( {
  "name": "Text",
  "category": "constant",
  "summary": "A fixed text, e.g. a label for a display.",
  "search": [ "text", "string", "constant", "konstante", "label", "word", "wort" ],
  "outputs": [ { "id": "out", "name": "Text", "type": "text" } ],
  "params": [ { "id": "value", "name": "Text", "type": "text", "default": "", "setting": true } ]
} );

static void constNumTick( node_ctx_t * t_n ) { outNum( t_n, OUT_OUT, paramNum( t_n, "value" ) ); }

static void constBoolTick( node_ctx_t * t_n ) { outBool( t_n, OUT_OUT, paramBool( t_n, "value" ) ); }

static void constColorTick( node_ctx_t * t_n ) { outColor( t_n, OUT_OUT, paramColor( t_n, "value" ) ); }

static void constTextTick( node_ctx_t * t_n ) { outText( t_n, OUT_OUT, paramStr( t_n, "value" ) ); }

const node_type_t g_node_const_num = {
  .type       = "const_num",
  .rev        = 1,
  .descriptor = kNumDescriptor,
  .tick       = constNumTick,
};

const node_type_t g_node_const_bool = {
  .type       = "const_bool",
  .rev        = 1,
  .descriptor = kBoolDescriptor,
  .tick       = constBoolTick,
};

const node_type_t g_node_const_color = {
  .type       = "const_color",
  .rev        = 1,
  .descriptor = kColorDescriptor,
  .tick       = constColorTick,
};

const node_type_t g_node_const_text = {
  .type       = "const_text",
  .rev        = 1,
  .descriptor = kTextDescriptor,
  .tick       = constTextTick,
};
