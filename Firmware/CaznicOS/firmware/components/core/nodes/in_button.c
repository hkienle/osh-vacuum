// in_button.c – Button (PLAN §4.5 Inputs): one on-board button, debounced and OR-ed with the app's virtual press by
// the buttons service. `click` fires on release before `long_ms`; `long` fires once when held `long_ms`. PLUS and MINUS
// held for the device menu (graph/menu.h) hold `long` back, and a press the menu takes over ends without `click`,
// `long` or `released`, so steps on those do not run when the chord was meant for the menu.
#include "graph/menu.h"
#include "nodes/nodes.h"
#include "services/buttons.h"

enum { OUT_DOWN, OUT_PRESSED, OUT_RELEASED, OUT_CLICK, OUT_LONG };

typedef struct {
  bool     last;
  bool     longFired;  // the long-press time has passed for this press (`long` fired, or the menu chord held it back)
  uint32_t downAtMs;
} button_state_t;

static const char kDescriptor[] = CZ_JSON( {
  "name": "Button",
  "category": "input",
  "summary": "One of the buttons on the board: TRIG, PLUS or MINUS.",
  "search": [ "button", "taste", "knopf", "press", "drücken", "trigger", "plus", "minus", "click", "long press" ],
  "info": "Also pressed by the virtual buttons on the dashboard. A press is accepted after 20 ms. While PLUS and MINUS are held together to open the device menu, they fire no Long press, and a press the menu takes over ends without Released or Click.",
  "outputs": [
    { "id": "down", "name": "Down", "type": "bool", "widget": "toggle", "info": "True while the button is held." },
    { "id": "pressed", "name": "Pressed", "type": "bool", "pulse": true },
    { "id": "released", "name": "Released", "type": "bool", "pulse": true },
    { "id": "click", "name": "Click", "type": "bool", "pulse": true,
      "info": "A short press: fires when the button is released before the long-press time." },
    { "id": "long", "name": "Long press", "type": "bool", "pulse": true,
      "info": "Fires once when the button has been held for the long-press time." }
  ],
  "params": [
    { "id": "button", "name": "Button", "type": "enum", "default": "trig", "rebuild": true,
      "options": [ { "v": "trig", "label": "TRIG" }, { "v": "plus", "label": "PLUS" }, { "v": "minus", "label": "MINUS" } ] },
    { "id": "long_ms", "name": "Long press", "type": "num", "default": 600, "min": 200, "max": 3000, "step": 50,
      "unit": "ms", "expert": true }
  ],
  "resources": [ "btn:{button}" ]
} );

static const char * const kButtons[] = { "trig", "plus", "minus", NULL };

static hal_button_t which( const node_ctx_t * t_n ) { return (hal_button_t)nodeEnumIndex( t_n, "button", kButtons, 0 ); }

static void buttonTick( node_ctx_t * t_n ) {

  button_state_t * st    = t_n->state;
  hal_button_t     btn   = which( t_n );
  bool             down  = buttonGraphDown( btn );
  uint32_t         now   = tickMs( t_n );
  bool             held  = down && st->last && now - st->downAtMs >= (uint32_t)paramNum( t_n, "long_ms" );
  bool             rise  = down && !st->last;
  bool             fall  = !down && st->last;
  bool             chord = BTN_TRIG != btn && menuHasChord();  // PLUS and MINUS held for the device menu
  bool             taken = fall && buttonDown( btn );           // still held: the menu took the buttons
  outBool( t_n, OUT_DOWN, down );
  outBool( t_n, OUT_PRESSED, rise );
  outBool( t_n, OUT_RELEASED, fall && !taken );
  outBool( t_n, OUT_CLICK, fall && !taken && !st->longFired );
  outBool( t_n, OUT_LONG, held && !st->longFired && !chord );
  if ( rise ) {

    st->downAtMs  = now;
    st->longFired = false;
  }
  st->longFired = st->longFired || held;
  st->last      = down;
}

const node_type_t g_node_button = {
  .type       = "button",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( button_state_t ),
  .tick       = buttonTick,
};
