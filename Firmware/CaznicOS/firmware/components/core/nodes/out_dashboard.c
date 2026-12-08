// out_dashboard.c – Dashboard displays: a large value, a chart of up to four lines and a peak with a reset button. They
// show what is wired into them as a card on the dashboard. Their inputs are marked live, so telemetry streams them like
// outputs and the app draws them; the device itself only keeps the peak (so it can be wired on as well).
#include <math.h>

#include "nodes/nodes.h"

static const char kValueDescriptor[] = CZ_JSON( {
  "name": "Dashboard value",
  "category": "output",
  "summary": "Shows a number large on the dashboard, e.g. the motor current.",
  "search": [ "value", "wert", "anzeige", "display", "number", "zahl", "readout", "dashboard", "show", "zeigen" ],
  "inputs": [ { "id": "value", "name": "Value", "type": "num", "live": true } ],
  "params": [
    { "id": "unit", "name": "Unit label", "type": "text", "default": "", "max_len": 8, "info": "Empty: the unit of the wired value." },
    { "id": "decimals", "name": "Decimals", "type": "enum", "default": "auto", "expert": true,
      "options": [ { "v": "auto", "label": "Like the wired value" }, { "v": 0, "label": "0" }, { "v": 1, "label": "1" },
                   { "v": 2, "label": "2" }, { "v": 3, "label": "3" } ] }
  ],
  "dashboard": { "widget": "big_value" }
} );

static const char kChartDescriptor[] = CZ_JSON( {
  "name": "Dashboard chart",
  "category": "output",
  "summary": "Draws up to four values over time on the dashboard, e.g. current and battery voltage.",
  "info": "Only wired lines are drawn. The app keeps the history while it is connected.",
  "search": [ "chart", "graph", "diagramm", "verlauf", "plot", "trend", "history", "line", "linie", "dashboard", "kurve" ],
  "inputs": [
    { "id": "a", "name": "Line 1", "type": "num", "live": true },
    { "id": "b", "name": "Line 2", "type": "num", "live": true },
    { "id": "c", "name": "Line 3", "type": "num", "live": true },
    { "id": "d", "name": "Line 4", "type": "num", "live": true }
  ],
  "params": [
    { "id": "window", "name": "Time span", "type": "enum", "default": 30,
      "options": [ { "v": 10, "label": "10 s" }, { "v": 30, "label": "30 s" }, { "v": 60, "label": "1 min" } ] },
    { "id": "scale", "name": "Scale", "type": "enum", "default": "auto",
      "options": [ { "v": "auto", "label": "Automatic" }, { "v": "fixed", "label": "Fixed" } ] },
    { "id": "min", "name": "Bottom", "type": "num", "default": 0, "show_if": { "param": "scale", "is": "fixed" } },
    { "id": "max", "name": "Top", "type": "num", "default": 100, "show_if": { "param": "scale", "is": "fixed" } },
    { "id": "unit", "name": "Unit label", "type": "text", "default": "", "max_len": 8, "info": "Empty: the unit of the first wired line." }
  ],
  "dashboard": { "widget": "chart" }
} );

static const char kPeakDescriptor[] = CZ_JSON( {
  "name": "Dashboard peak",
  "category": "output",
  "summary": "Shows the highest (or lowest) value since the last reset on the dashboard, with a reset button.",
  "info": "For example the highest current of a run: wire the trigger into Reset, so every run starts again.",
  "search": [ "peak", "spitze", "max", "maximum", "min", "minimum", "hold", "record", "dashboard", "anzeige", "reset" ],
  "inputs": [
    { "id": "value", "name": "Value", "type": "num", "live": true },
    { "id": "reset", "name": "Reset", "type": "bool", "info": "Turning on starts again from the current value." },
    { "id": "press", "name": "Reset button", "type": "bool", "expert": true, "info": "The dashboard's Reset button holds this on; it can also be wired." }
  ],
  "outputs": [ { "id": "peak", "name": "Peak", "type": "num" } ],
  "params": [
    { "id": "mode", "name": "Keep", "type": "enum", "default": "max",
      "options": [ { "v": "max", "label": "Highest" }, { "v": "min", "label": "Lowest" } ] },
    { "id": "unit", "name": "Unit label", "type": "text", "default": "", "max_len": 8, "info": "Empty: the unit of the wired value." },
    { "id": "decimals", "name": "Decimals", "type": "enum", "default": "auto", "expert": true,
      "options": [ { "v": "auto", "label": "Like the wired value" }, { "v": 0, "label": "0" }, { "v": 1, "label": "1" },
                   { "v": 2, "label": "2" }, { "v": 3, "label": "3" } ] }
  ],
  "dashboard": { "widget": "peak" }
} );

enum { IN_VALUE, IN_RESET, IN_PRESS };
enum { OUT_PEAK };

typedef struct {
  bool  known;
  bool  lastReset;
  float peak;
} dsp_peak_t;

static void displayTick( node_ctx_t * t_n ) { (void)t_n; }  // the app draws the live inputs

// Like the Peak hold block; Reset and the dashboard's button both start again on their rising edge. Nothing wired
// shows no peak.
static void peakTick( node_ctx_t * t_n ) {

  dsp_peak_t * st    = t_n->state;
  bool         reset = inBool( t_n, IN_RESET ) || inBool( t_n, IN_PRESS );
  if ( reset && !st->lastReset ) {

    st->known = false;
  }
  st->lastReset = reset;
  float v       = inConnected( t_n, IN_VALUE ) ? inNum( t_n, IN_VALUE ) : NAN;  // unwired is no reading, not 0
  if ( !isnan( v ) ) {

    bool high = !paramIs( t_n, "mode", "min" );
    if ( !st->known || ( high ? v > st->peak : v < st->peak ) ) {

      st->peak = v;
    }
    st->known = true;
  }
  if ( st->known ) {

    outNum( t_n, OUT_PEAK, st->peak );
  }
  else {

    outInvalid( t_n, OUT_PEAK );
  }
}

const node_type_t g_node_dsp_value = {
  .type       = "dsp_value",
  .rev        = 1,
  .descriptor = kValueDescriptor,
  .tick       = displayTick,
};

const node_type_t g_node_dsp_chart = {
  .type       = "dsp_chart",
  .rev        = 1,
  .descriptor = kChartDescriptor,
  .tick       = displayTick,
};

const node_type_t g_node_dsp_peak = {
  .type       = "dsp_peak",
  .rev        = 1,
  .descriptor = kPeakDescriptor,
  .stateSize  = sizeof( dsp_peak_t ),
  .tick       = peakTick,
};
