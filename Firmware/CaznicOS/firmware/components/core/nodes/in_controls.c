// in_controls.c – Dashboard controls (proposal §4.2): a switch, a slider, a choice and a button on the dashboard. The
// value of switch, slider and choice is a setting (pinned when the block is added): it is changed on the dashboard,
// in the Settings tab or in the device menu, kept on the device as a set value, and never rewrites the
// configuration. The button is pressed from the dashboard (the app forces its Press input while held) or wired.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "nodes/nodes.h"

enum { kChoiceMax = 8 };

static const char kSwitchDescriptor[] = CZ_JSON( {
  "name": "Dashboard switch",
  "category": "input",
  "summary": "An on/off switch on the dashboard, in Settings and in the device menu, e.g. Turbo allowed.",
  "search": [ "switch", "schalter", "toggle", "dashboard", "control", "variable", "flag", "setting", "einstellung", "on/off" ],
  "outputs": [ { "id": "on", "name": "On", "type": "bool" } ],
  "params": [ { "id": "value", "name": "On", "type": "bool", "default": false, "setting": true } ],
  "dashboard": { "widget": "control" }
} );

static const char kSliderDescriptor[] = CZ_JSON( {
  "name": "Dashboard slider",
  "category": "input",
  "summary": "A slider on the dashboard, in Settings and in the device menu, e.g. the LED brightness.",
  "search": [ "slider", "regler", "schieberegler", "dashboard", "control", "variable", "setting", "einstellung", "value", "level" ],
  "outputs": [ { "id": "value", "name": "Value", "type": "num" } ],
  "params": [
    { "id": "value", "name": "Value", "type": "num", "default": 50, "setting": true,
      "range_from": { "min": "min", "max": "max", "step": "step", "unit": "unit" } },
    { "id": "min", "name": "Minimum", "type": "num", "default": 0 },
    { "id": "max", "name": "Maximum", "type": "num", "default": 100 },
    { "id": "step", "name": "Step", "type": "num", "default": 1, "min": 0.001 },
    { "id": "unit", "name": "Unit label", "type": "text", "default": "%", "max_len": 8 }
  ],
  "dashboard": { "widget": "control" }
} );

static const char kChoiceDescriptor[] = CZ_JSON( {
  "name": "Dashboard choice",
  "category": "input",
  "summary": "A choice of up to eight options on the dashboard, in Settings and in the device menu, e.g. Eco, Normal, Turbo.",
  "search": [ "choice", "auswahl", "mode", "modus", "options", "dashboard", "control", "variable", "setting", "einstellung", "select" ],
  "outputs": [
    { "id": "index", "name": "Number", "type": "num", "info": "0 for the first option, 1 for the second, …" },
    { "id": "text", "name": "Option", "type": "text" }
  ],
  "params": [
    { "id": "value", "name": "Chosen", "type": "num", "default": 0, "min": 0, "max": 7, "step": 1, "setting": true,
      "labels_from": "options" },
    { "id": "options", "name": "Options", "type": "text", "default": "Eco, Normal, Turbo", "info": "Up to eight, separated by commas (32 characters in all)." }
  ],
  "dashboard": { "widget": "control" }
} );

static const char kButtonDescriptor[] = CZ_JSON( {
  "name": "Dashboard button",
  "category": "input",
  "summary": "A button on the dashboard: on while held, with a pulse when pressed.",
  "search": [ "button", "taster", "knopf", "dashboard", "control", "press", "trigger", "push" ],
  "inputs": [ { "id": "press", "name": "Press", "type": "bool", "expert": true, "info": "The dashboard holds this on while the button is pressed; it can also be wired." } ],
  "outputs": [
    { "id": "down", "name": "Down", "type": "bool" },
    { "id": "pressed", "name": "Pressed", "type": "bool", "pulse": true }
  ],
  "dashboard": { "widget": "control" }
} );

typedef struct {
  bool last;
} button_state_t;

static void switchTick( node_ctx_t * t_n ) { outBool( t_n, 0, paramBool( t_n, "value" ) ); }

static void sliderTick( node_ctx_t * t_n ) {

  outNum( t_n, 0, nodeClamp( paramNum( t_n, "value" ), paramNum( t_n, "min" ), paramNum( t_n, "max" ) ) );
}

static void choiceTick( node_ctx_t * t_n ) {

  char         text[kTextMax + 1];
  const char * list  = paramStr( t_n, "options" );
  int          count = valueListItem( list, -1, kChoiceMax, text, sizeof text );
  if ( count < 1 ) {

    outInvalid( t_n, 0 );
    outInvalid( t_n, 1 );
    return;
  }
  int k = (int)nodeClamp( roundf( paramNum( t_n, "value" ) ), 0, (float)( count - 1 ) );
  valueListItem( list, k, kChoiceMax, text, sizeof text );
  outNum( t_n, 0, (float)k );
  outText( t_n, 1, text );
}

static void buttonTick( node_ctx_t * t_n ) {

  button_state_t * st   = t_n->state;
  bool             down = inBool( t_n, 0 );
  outBool( t_n, 0, down );
  outBool( t_n, 1, down && !st->last );
  st->last = down;
}

const node_type_t g_node_ctl_switch = {
  .type       = "ctl_switch",
  .rev        = 1,
  .descriptor = kSwitchDescriptor,
  .tick       = switchTick,
};

const node_type_t g_node_ctl_slider = {
  .type       = "ctl_slider",
  .rev        = 1,
  .descriptor = kSliderDescriptor,
  .tick       = sliderTick,
};

const node_type_t g_node_ctl_choice = {
  .type       = "ctl_choice",
  .rev        = 1,
  .descriptor = kChoiceDescriptor,
  .tick       = choiceTick,
};

const node_type_t g_node_ctl_button = {
  .type       = "ctl_button",
  .rev        = 1,
  .descriptor = kButtonDescriptor,
  .stateSize  = sizeof( button_state_t ),
  .tick       = buttonTick,
};
