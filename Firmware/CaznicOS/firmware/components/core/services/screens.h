// screens.h – The display screens (proposal §3): ready-made layouts for the slots of a display node, the device menu
// and short notes, drawn with gfx. The same code runs on the device and, compiled to WebAssembly, in the app's mirror
// and preview, so both show the same pixels. A view is plain data: what the device sends as a display's UI state
// (scrViewToJson) is what the app renders (scrViewFromJson).
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "caznic/limits.h"
#include "cJSON.h"
#include "services/gfx.h"

enum {
  kScrSlots    = 4,   // text slots of one screen
  kScrMax      = 4,   // screens of one display node
  kScrTrend    = 64,  // samples of the Trend screen (the last 30 s)
  kScrMenuRows = 8,   // menu rows a view carries (a window around the cursor)
  kScrNoteMax  = 64,  // characters of a note
};

typedef enum {
  SCR_NONE = 0,
  SCR_LINES,       // Four lines: today's panel (lines 1–4 and a bar)
  SCR_BIG,         // Big number
  SCR_NUMBER_BAR,  // Number + bar
  SCR_BAR,         // Bar
  SCR_TWO,         // Two numbers
  SCR_BIG_TWO,     // Big + two small
  SCR_ROWS,        // Three rows
  SCR_TILES,       // Four tiles
  SCR_GAUGE,       // Gauge
  SCR_TREND,       // Trend: the last 30 s as a line
  SCR_ICON,        // Icon + text
  SCR_BATTERY,     // Battery
  SCR_FILL,        // Number + fill: icon and number, the whole screen filling up as the bar
  SCR_TYPE_COUNT
} scr_type_t;

typedef struct {
  const char * id;                 // "big"
  const char * name;               // "Big number"
  uint8_t      minHeight;          // smallest display height in pixels the layout works on
  uint8_t      slotCount;          // text slots it uses, from the first
  const char * slots[kScrSlots];   // their names on the node
  const char * bar;                // name of the bar slot (percent), NULL when unused
  uint8_t      labels;             // labels it shows, for the first slots (Bar: for the bar)
} scr_info_t;

typedef struct {
  uint8_t type;      // scr_type_t
  uint8_t icon;      // gfx_icon_t of Icon + text and Number + fill
  int8_t  decimals;  // decimals of numbers, -1 = as the wired output sends them
  float   bar;       // percent, NAN = not wired
  char    slots[kScrSlots][kTextMax + 1];  // internal text form
  char    labels[kTextMax + 1];            // separated by commas
  uint8_t trendCount;                      // valid samples, oldest first
  float   trend[kScrTrend];
} scr_screen_t;

typedef struct {
  char label[kTextMax + 1];
  char value[kTextMax + 1];
} scr_row_t;

typedef struct {
  uint8_t   count;    // rows in this window of the menu
  uint8_t   cursor;   // the selected row, an index into rows
  bool      editing;  // the selected row's value is being changed
  scr_row_t rows[kScrMenuRows];
} scr_menu_t;

typedef enum { SCR_VIEW_SCREEN = 0, SCR_VIEW_MENU, SCR_VIEW_NOTE } scr_mode_t;

typedef struct {
  bool         on;
  uint8_t      scale;  // text size of Four lines (1 or 2)
  uint8_t      mode;   // scr_mode_t
  char         note[kScrNoteMax + 1];
  scr_screen_t screen;
  scr_menu_t   menu;
} scr_view_t;

// The screen types and icons by index and by id. scrInfo returns NULL past the table.
const scr_info_t * scrInfo( uint8_t t_type );
int                scrTypeById( const char * t_id );  // -1 when unknown
const char *       scrIconId( uint8_t t_icon );       // NULL past the icons a screen offers
const char *       scrIconLabel( uint8_t t_icon );    // its name in the app ("Battery"), NULL past them
int                scrIconById( const char * t_id );  // -1 when unknown
bool               scrFits( uint8_t t_type, uint16_t t_height );
bool               scrHasIcon( uint8_t t_type );  // the type shows the screen's icon

// The title of the menu, saying that motor and actuators are off while it is open.
extern const char * const kScrMenuTitle;

// Clears the framebuffer and draws the view.
void scrRender( const gfx_fb_t * t_fb, const scr_view_t * t_view );

// The view as the display's UI state for the mirror (texts in UTF-8), and back. FromJson fills a cleared view and
// returns false when the JSON is not a view.
cJSON * scrViewToJson( const scr_view_t * t_view );
bool    scrViewFromJson( const cJSON * t_json, scr_view_t * t_view );
