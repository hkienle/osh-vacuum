// menu.h – The device menu (proposal §3.3).
//
// - Opening and closing: PLUS and MINUS held together (without TRIG) for kMenuChordMs. The same chord closes it, as
//   do kMenuIdleMs without a press. While the motor runs it does not open; the display says so for a moment.
// - Where: on the display the configuration names ("menu": {"display": "<node>"}), else on the first display that
//   draws. "menu": false turns it off.
// - While it is open, PLUS, MINUS and TRIG belong to it: the graph's Button nodes see them released until all three
//   are let go after it closed. Motor and actuators are off (a safety inhibit), and its title says so.
// - Rows: the configuration's settings that are a number, on/off or a choice, in their order and with their labels,
//   then Info (battery, temperature, firmware) and Close.
// - Keys: PLUS / MINUS move; a TRIG click edits a value and confirms it; while editing PLUS / MINUS change it (held:
//   repeated); a long MINUS goes back (from Info to the list, from the list out of the menu).
// - A confirmed value becomes a set value of the configuration (graph/layers.h), as from the Settings tab: the link
//   task takes it with menuTakeSet.
//
// Control task inside runtimeTick (under the runtime lock), except where noted.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "caznic/limits.h"
#include "graph/compile.h"
#include "services/screens.h"

enum {
  kMenuChordMs   = 2000,   // PLUS + MINUS held this long opens or closes the menu
  kMenuIdleMs    = 20000,  // closes after this long without a press
  kMenuLongMs    = 800,    // a long MINUS goes back
  kMenuRepeatMs  = 500,    // while editing, a held PLUS / MINUS repeats after this long …
  kMenuRepeatEvery = 150,  // … every this long
  kMenuNoteMs    = 3000,   // a note stays this long
  kMenuSetQueue  = 4,      // confirmed values waiting for the link task
};

// A confirmed value for the link task: "<node>.<param>" and the value of the parameter's type.
typedef enum { MENU_SET_NUM = 0, MENU_SET_BOOL, MENU_SET_STR } menu_set_kind_t;
typedef struct {
  char    key[kIdMax + 1 + 32 + 1];
  uint8_t kind;  // menu_set_kind_t
  float   num;   // MENU_SET_NUM (also an enum's numeric value), MENU_SET_BOOL (0 / 1)
  char    str[kTextMax + 1];  // MENU_SET_STR: an enum's string value
} menu_set_t;

// Closed, no queue (boot, tests).
void menuInit( void );

// The firmware version the Info page shows (boot).
void menuSetFirmware( const char * t_version );

// Every tick, before the nodes: buttons, chord, timeout, keys. t_graph is the running graph (NULL when none); a new
// graph closes the menu.
void menuStep( const graph_t * t_graph, uint32_t t_nowMs );

// True while the menu (or its note) is on the display node t_node; then t_view gets the menu or the note. The first
// display that asks takes the menu when the configuration names none.
bool menuShows( const char * t_node, scr_view_t * t_view );

// True while the menu is open.
bool menuOpen( void );

// Link task, under the runtime lock: takes the oldest confirmed value. False when none waits.
bool menuTakeSet( menu_set_t * t_out );
