// menu.c – The device menu: the chord, the keys, the rows from the configuration's settings, and what the display
// shows while it is open (see menu.h).
#include "graph/menu.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "base/json.h"
#include "base/value.h"
#include "graph/catalog.h"
#include "graph/layers.h"
#include "services/battery.h"
#include "services/buttons.h"
#include "services/motor.h"
#include "services/ntc.h"
#include "services/safety.h"

typedef enum { PAGE_LIST = 0, PAGE_INFO } page_t;
enum { kInfoRows = 4, kItemsMax = kMaxSettings + 3 };
enum { ITEM_INFO = -1, ITEM_CLOSE = -2, ITEM_BLE = -3 };

typedef struct {
  int16_t      node;   // index in the graph; < 0: a row of the menu's own (ITEM_*)
  int8_t       param;  // index in the node's parameters
  const char * label;  // the setting's label (UTF-8), NULL = the parameter's name
} item_t;

static const graph_t * m_graph;
static bool            m_menuOn;          // the configuration does not turn the menu off
static uint16_t        m_screens[kMaxDriverNodes];  // the graph's display nodes (driver nodes), in its order
static uint8_t         m_screenCount;
static int             m_named;           // the display node the configuration names, -1 = none (or not a display)
static int             m_screen;          // the display node the menu (or its note) is on, -1 = none
static char            m_display[kIdMax + 1];  // … its id ("" = none)
static volatile bool   m_chord;           // menuHasChord
static volatile bool   m_bleButton;       // Bluetooth's mode is "button": the menu has the "Bluetooth visible" row
static volatile bool   m_bleVisible;
static volatile uint8_t m_bleAsked;       // clicks on "Bluetooth visible" (control task) …
static volatile uint8_t m_bleTaken;       // … and those the link task took
static bool            m_open;
static bool            m_owned;           // the buttons belong to the menu (until all are released after it closed)
static bool            m_waitRelease;     // keys count only after PLUS and MINUS were let go
static page_t          m_page;
static item_t          m_items[kItemsMax];
static uint8_t         m_count;
static uint8_t         m_cursor;
static uint8_t         m_infoCursor;
static bool            m_editing;
static float           m_editNum;         // num and bool
static int             m_editOption;      // enum: index into the options
static uint32_t        m_lastKeyMs;
static uint32_t        m_chordSinceMs;
static bool            m_chordFired;
static uint32_t        m_minusSinceMs;
static bool            m_minusLong;
static uint32_t        m_repeatAtMs;
static bool            m_prev[BTN_COUNT];
static char            m_note[kScrNoteMax + 1];
static uint32_t        m_noteUntilMs;
static char            m_firmware[16];
static menu_set_t      m_queue[kMenuSetQueue];
static uint8_t         m_queued;

void menuInit( void ) {

  m_graph       = NULL;
  m_menuOn      = true;
  m_screenCount = 0;
  m_named       = -1;
  m_screen      = -1;
  m_display[0]  = '\0';
  m_chord       = false;
  m_bleAsked    = m_bleTaken;
  m_open        = false;
  m_owned       = false;
  m_waitRelease = false;
  m_editing     = false;
  m_count       = 0;
  m_chordSinceMs = 0;
  m_chordFired  = false;
  m_noteUntilMs = 0;
  m_note[0]     = '\0';
  m_queued      = 0;
  memset( m_prev, 0, sizeof m_prev );
}

void menuSetFirmware( const char * t_version ) { strCopy( m_firmware, sizeof m_firmware, t_version ? t_version : "" ); }

bool menuOpen( void ) { return m_open; }

bool menuHasChord( void ) { return m_chord; }

void menuSetBluetooth( bool t_buttonMode, bool t_visible ) {

  m_bleButton  = t_buttonMode;
  m_bleVisible = t_visible;
}

bool menuTakeBluetooth( void ) {

  uint8_t asked = m_bleAsked;
  if ( asked == m_bleTaken ) {

    return false;
  }
  m_bleTaken = asked;
  return true;
}

static bool due( uint32_t t_now, uint32_t t_at ) { return (int32_t)( t_now - t_at ) >= 0; }

// ---------------------------------------------------------------- rows

static const param_desc_t * itemParam( const item_t * t_it ) {

  return &m_graph->nodes[t_it->node].desc->params[t_it->param];
}

static const param_val_t * itemValue( const item_t * t_it ) { return &m_graph->nodes[t_it->node].params[t_it->param]; }

// The settings the menu can change: a number, on/off or a choice that a set value may replace.
static void buildItems( void ) {

  m_count = 0;
  const config_t * cfg = m_graph ? m_graph->cfg : NULL;
  for ( uint16_t k = 0; cfg && k < cfg->settingCount && m_count < kItemsMax - 3; ++k ) {

    int node = graphFindNode( m_graph, cfg->settings[k].node );
    int p    = node >= 0 ? paramIndex( m_graph->nodes[node].desc, cfg->settings[k].param ) : -1;
    if ( p < 0 ) {

      continue;
    }
    const param_desc_t * d = &m_graph->nodes[node].desc->params[p];
    if ( ( PT_NUM == d->type || PT_BOOL == d->type || PT_ENUM == d->type ) && layersSettable( d ) ) {

      m_items[m_count++] = ( item_t ){ (int16_t)node, (int8_t)p, cfg->settings[k].label };
    }
  }
  if ( m_bleButton ) {

    m_items[m_count++] = ( item_t ){ ITEM_BLE, 0, "Bluetooth visible" };
  }
  m_items[m_count++] = ( item_t ){ ITEM_INFO, 0, "Info" };
  m_items[m_count++] = ( item_t ){ ITEM_CLOSE, 0, "Close" };
}

// The value of another parameter of the item's node, NULL when there is none.
static const param_val_t * siblingValue( const item_t * t_it, const char * t_id ) {

  const node_ctx_t * n = &m_graph->nodes[t_it->node];
  int                p = t_id ? paramIndex( n->desc, t_id ) : -1;
  return p >= 0 ? &n->params[p] : NULL;
}

typedef struct {
  float   min;
  float   max;
  float   step;
  bool    hasMin;
  bool    hasMax;
  uint8_t decimals;
  char    unit[12];  // internal text
} num_range_t;

// Range, step and unit of a number setting: the parameter's own, or the values of the parameters its descriptor names
// in `range_from` (the dashboard slider's Minimum, Maximum, Step and Unit label).
static void numRange( const item_t * t_it, num_range_t * t_r ) {

  const param_desc_t * d    = itemParam( t_it );
  const cJSON *        from = cJSON_GetObjectItemCaseSensitive( d->json, "range_from" );
  const param_val_t *  min  = siblingValue( t_it, jsonStr( from, "min", NULL ) );
  const param_val_t *  max  = siblingValue( t_it, jsonStr( from, "max", NULL ) );
  const param_val_t *  step = siblingValue( t_it, jsonStr( from, "step", NULL ) );
  const param_val_t *  unit = siblingValue( t_it, jsonStr( from, "unit", NULL ) );
  float                st   = step ? step->num : (float)jsonNum( d->json, "step", 0 );
  t_r->hasMin               = min || d->hasMin;
  t_r->min                  = min ? min->num : d->min;
  t_r->hasMax               = max || d->hasMax;
  t_r->max                  = max ? max->num : d->max;
  t_r->step                 = st > 0 ? st : 1.0f;
  t_r->decimals             = t_r->step >= 1 ? 0 : t_r->step >= 0.1f ? 1 : 2;
  if ( unit ) {

    strCopy( t_r->unit, sizeof t_r->unit, unit->str ? unit->str : "" );
  } else {

    valueTextFromUtf8( jsonStr( d->json, "unit", "" ), t_r->unit, sizeof t_r->unit );
  }
}

// A number setting whose values pick entries of a text list (`labels_from`, the dashboard choice): the number of
// entries (0: not such a setting) and entry t_k into t_out.
static int itemLabels( const item_t * t_it, int t_k, char * t_out, size_t t_size ) {

  enum { kLabelsMax = 8 };
  const param_val_t * list = siblingValue( t_it, jsonStr( itemParam( t_it )->json, "labels_from", NULL ) );
  return list && list->str ? valueListItem( list->str, t_k, kLabelsMax, t_out, t_size ) : 0;
}

// The entry a number picks: rounded and limited to the t_count entries.
static int labelIndex( float t_num, int t_count ) {

  int k = (int)roundf( t_num );
  return k < 0 ? 0 : k >= t_count ? t_count - 1 : k;
}

// Index of the option an enum value has, 0 when none matches.
static int optionOf( const param_desc_t * t_d, const param_val_t * t_v ) {

  int           k = 0;
  const cJSON * o;
  cJSON_ArrayForEach( o, t_d->options ) {

    const cJSON * v = cJSON_GetObjectItemCaseSensitive( o, "v" );
    if ( ( cJSON_IsString( v ) && t_v->str && 0 == strcmp( v->valuestring, t_v->str ) ) ||
         ( cJSON_IsNumber( v ) && (float)v->valuedouble == t_v->num ) ) {

      return k;
    }
    k++;
  }
  return 0;
}

// The text of a value in the menu (internal form): a number with its unit, On / Off, an option's label.
static void menuValueText( const item_t * t_it, float t_num, int t_option, char * t_out, size_t t_size ) {

  const param_desc_t * t_d    = itemParam( t_it );
  int                  labels = PT_NUM == t_d->type ? itemLabels( t_it, -1, NULL, 0 ) : 0;
  if ( labels > 0 ) {

    itemLabels( t_it, labelIndex( t_num, labels ), t_out, t_size );
  } else if ( PT_BOOL == t_d->type ) {

    snprintf( t_out, t_size, "%s", t_num != 0 ? "On" : "Off" );
  } else if ( PT_ENUM == t_d->type ) {

    valueTextFromUtf8( jsonStr( cJSON_GetArrayItem( t_d->options, t_option ), "label", "?" ), t_out, t_size );
  } else {

    num_range_t r;
    numRange( t_it, &r );
    valueFormatNum( t_num, r.decimals, r.unit, t_out, t_size );
  }
}

static void itemRow( const item_t * t_it, bool t_edited, scr_row_t * t_row ) {

  if ( t_it->node < 0 ) {

    strCopy( t_row->label, sizeof t_row->label, t_it->label );
    strCopy( t_row->value, sizeof t_row->value, ITEM_BLE != t_it->node ? "" : m_bleVisible ? "On" : "Off" );
    return;
  }
  const param_desc_t * d = itemParam( t_it );
  valueTextFromUtf8( t_it->label && t_it->label[0] ? t_it->label : jsonStr( d->json, "name", d->id ), t_row->label,
                     sizeof t_row->label );
  if ( t_edited ) {

    menuValueText( t_it, m_editNum, m_editOption, t_row->value, sizeof t_row->value );
  } else {

    const param_val_t * v = itemValue( t_it );
    menuValueText( t_it, v->num, PT_ENUM == d->type ? optionOf( d, v ) : 0, t_row->value, sizeof t_row->value );
  }
}

static void infoRow( uint8_t t_k, scr_row_t * t_row ) {

  static const char * const kLabels[kInfoRows] = { "Battery", "Temperature", "Firmware", "Back" };
  strCopy( t_row->label, sizeof t_row->label, kLabels[t_k] );
  if ( 0 == t_k ) {

    battery_t b;
    batteryGet( &b );
    if ( b.valid && b.onBattery && isfinite( b.soc ) ) {

      char pct[12], volts[12];
      valueFormatNum( b.soc, 0, "%", pct, sizeof pct );
      valueFormatNum( b.voltage, 1, "V", volts, sizeof volts );
      snprintf( t_row->value, sizeof t_row->value, "%s %s", pct, volts );
    } else if ( b.valid && b.onBattery ) {

      valueFormatNum( b.voltage, 1, "V", t_row->value, sizeof t_row->value );
    } else {

      strCopy( t_row->value, sizeof t_row->value, b.valid ? "USB" : "--" );
    }
  } else if ( 1 == t_k ) {

    float c;
    if ( ntcChipC( &c ) ) {

      valueFormatNum( c, 0, "\x7F" "C", t_row->value, sizeof t_row->value );
    } else {

      strCopy( t_row->value, sizeof t_row->value, "--" );
    }
  } else if ( 2 == t_k ) {

    strCopy( t_row->value, sizeof t_row->value, m_firmware );
  }
}

// ---------------------------------------------------------------- opening, closing, keys

static void note( const char * t_text, uint32_t t_now ) {

  strCopy( m_note, sizeof m_note, t_text );
  m_noteUntilMs = t_now + kMenuNoteMs;
  if ( !m_noteUntilMs ) {

    m_noteUntilMs = 1;
  }
}

static void closeMenu( void ) {

  if ( m_open ) {

    m_open    = false;
    m_editing = false;
    safetySetMenu( false );
  }
}

static void openMenu( uint32_t t_now ) {

  motor_state_t motor = motorState();
  if ( MOTOR_OFF != motor && MOTOR_FAULT != motor ) {

    note( "Stop the motor to open the menu", t_now );
    return;
  }
  buildItems();
  m_open        = true;
  m_page        = PAGE_LIST;
  m_cursor      = 0;
  m_editing     = false;
  m_waitRelease = true;
  m_owned       = true;
  m_lastKeyMs   = t_now;
  m_noteUntilMs = 0;
  buttonsSetOwned( true );
  safetySetMenu( true );
}

static void post( const item_t * t_it ) {

  const param_desc_t * d = itemParam( t_it );
  if ( m_queued == kMenuSetQueue ) {

    memmove( m_queue, m_queue + 1, ( kMenuSetQueue - 1 ) * sizeof m_queue[0] );
    m_queued--;
  }
  menu_set_t * s = &m_queue[m_queued++];
  memset( s, 0, sizeof *s );
  snprintf( s->key, sizeof s->key, "%s.%s", m_graph->nodes[t_it->node].id, d->id );
  if ( PT_ENUM == d->type ) {

    const cJSON * v = cJSON_GetObjectItemCaseSensitive( cJSON_GetArrayItem( d->options, m_editOption ), "v" );
    s->kind         = cJSON_IsString( v ) ? MENU_SET_STR : MENU_SET_NUM;
    s->num          = cJSON_IsNumber( v ) ? (float)v->valuedouble : 0;
    strCopy( s->str, sizeof s->str, cJSON_IsString( v ) ? v->valuestring : "" );
  } else {

    s->kind = PT_BOOL == d->type ? MENU_SET_BOOL : MENU_SET_NUM;
    s->num  = m_editNum;
  }
}

static void change( int t_dir ) {

  const item_t *       it     = &m_items[m_cursor];
  const param_desc_t * d      = itemParam( it );
  int                  labels = PT_NUM == d->type ? itemLabels( it, -1, NULL, 0 ) : 0;
  if ( labels > 0 ) {

    m_editNum = (float)( ( labelIndex( m_editNum, labels ) + t_dir + labels ) % labels );
  } else if ( PT_BOOL == d->type ) {

    m_editNum = m_editNum != 0 ? 0 : 1;
  } else if ( PT_ENUM == d->type ) {

    int n        = cJSON_GetArraySize( d->options );
    m_editOption = n ? ( m_editOption + t_dir + n ) % n : 0;
  } else {

    num_range_t r;
    numRange( it, &r );
    float v   = roundf( ( m_editNum + (float)t_dir * r.step ) / r.step ) * r.step;
    v         = r.hasMin && v < r.min ? r.min : v;
    m_editNum = r.hasMax && v > r.max ? r.max : v;
  }
}

static void move( int t_dir ) {

  uint8_t * cursor = PAGE_INFO == m_page ? &m_infoCursor : &m_cursor;
  uint8_t   count  = PAGE_INFO == m_page ? kInfoRows : m_count;
  int       next   = *cursor + t_dir;
  *cursor          = (uint8_t)( next < 0 ? 0 : next >= count ? count - 1 : next );
}

static void back( void ) {

  if ( m_editing ) {

    m_editing = false;
  } else if ( PAGE_INFO == m_page ) {

    m_page = PAGE_LIST;
  } else {

    closeMenu();
  }
}

static void click( void ) {

  if ( PAGE_INFO == m_page ) {

    if ( kInfoRows - 1 == m_infoCursor ) {

      m_page = PAGE_LIST;
    }
    return;
  }
  const item_t * it = &m_items[m_cursor];
  if ( m_editing ) {

    post( it );
    m_editing = false;
  } else if ( ITEM_INFO == it->node ) {

    m_page       = PAGE_INFO;
    m_infoCursor = 0;
  } else if ( ITEM_CLOSE == it->node ) {

    closeMenu();
  } else if ( ITEM_BLE == it->node ) {

    m_bleAsked = (uint8_t)( m_bleAsked + 1 );  // the link task makes the device visible (menuTakeBluetooth)
  } else {

    const param_desc_t * d = itemParam( it );
    const param_val_t *  v = itemValue( it );
    m_editNum              = v->num;
    m_editOption           = PT_ENUM == d->type ? optionOf( d, v ) : 0;
    m_editing              = true;
  }
}

// PLUS: on press (repeating while editing). MINUS: while editing like PLUS; else a short press moves on release and
// a long one goes back. TRIG: on release.
static void keys( const bool t_down[BTN_COUNT], uint32_t t_now ) {

  bool plusPress  = t_down[BTN_PLUS] && !m_prev[BTN_PLUS];
  bool minusPress = t_down[BTN_MINUS] && !m_prev[BTN_MINUS];
  bool minusUp    = !t_down[BTN_MINUS] && m_prev[BTN_MINUS];
  bool trigUp     = !t_down[BTN_TRIG] && m_prev[BTN_TRIG];
  if ( plusPress || minusPress || trigUp || minusUp ) {

    m_lastKeyMs = t_now;
  }
  if ( m_editing ) {

    if ( plusPress || minusPress ) {

      change( plusPress ? 1 : -1 );
      m_repeatAtMs = t_now + kMenuRepeatMs;
    } else if ( ( t_down[BTN_PLUS] != t_down[BTN_MINUS] ) && due( t_now, m_repeatAtMs ) ) {

      change( t_down[BTN_PLUS] ? 1 : -1 );
      m_repeatAtMs = t_now + kMenuRepeatEvery;
      m_lastKeyMs  = t_now;
    }
  } else {

    if ( plusPress ) {

      move( -1 );
    }
    if ( minusPress ) {

      m_minusSinceMs = t_now;
      m_minusLong    = false;
    }
    if ( t_down[BTN_MINUS] && !m_minusLong && t_now - m_minusSinceMs >= kMenuLongMs ) {

      m_minusLong = true;
      back();
    }
    if ( minusUp && !m_minusLong ) {

      move( 1 );
    }
  }
  if ( m_open && trigUp ) {

    click();
  }
}

// The display nodes of a new graph (driver nodes with a "display" block, at most kMaxDriverNodes) and the one its
// configuration names.
static void findScreens( void ) {

  m_screenCount      = 0;
  m_named            = -1;
  m_screen           = -1;
  m_display[0]       = '\0';
  m_noteUntilMs      = 0;
  const char * named = m_graph ? m_graph->cfg->menuDisplay : NULL;
  for ( uint16_t k = 0; m_graph && k < m_graph->count && m_screenCount < kMaxDriverNodes; ++k ) {

    const node_ctx_t * n = &m_graph->nodes[k];
    if ( n->entry && jsonGet( jsonGet( n->entry->json, "driver" ), "display" ) ) {

      m_screens[m_screenCount++] = k;
      m_named                    = named && 0 == strcmp( named, n->id ) ? (int)k : m_named;
    }
  }
}

static bool screenWorks( int t_k ) { return t_k >= 0 && NODE_OK == m_graph->nodes[t_k].status; }

// The display the menu opens on now: the one the configuration names if it works, else the first that works; -1 when
// none does (a stale name, or a display that is missing or failed, must not hide an open menu).
static int usableScreen( void ) {

  if ( !m_menuOn || !m_graph ) {

    return -1;
  }
  if ( screenWorks( m_named ) ) {

    return m_named;
  }
  for ( uint8_t k = 0; k < m_screenCount; ++k ) {

    if ( screenWorks( m_screens[k] ) ) {

      return m_screens[k];
    }
  }
  return -1;
}

void menuStep( const graph_t * t_graph, uint32_t t_nowMs ) {

  if ( t_graph != m_graph ) {

    closeMenu();
    m_graph  = t_graph;
    m_menuOn = !t_graph || t_graph->cfg->menuOn;
    findScreens();
  }
  bool down[BTN_COUNT];
  for ( int k = 0; k < BTN_COUNT; ++k ) {

    down[k] = buttonDown( (hal_button_t)k );
  }
  if ( m_open && !screenWorks( m_screen ) ) {

    closeMenu();  // its display went away: the buttons return to the graph once all three are let go
  }
  int  screen = usableScreen();
  bool chord  = down[BTN_PLUS] && down[BTN_MINUS] && !down[BTN_TRIG];
  m_chord     = chord && ( m_open || screen >= 0 );
  if ( !chord ) {

    m_chordSinceMs = 0;
    m_chordFired   = false;
  } else if ( !m_chordSinceMs ) {

    m_chordSinceMs = t_nowMs ? t_nowMs : 1;
  } else if ( !m_chordFired && t_nowMs - m_chordSinceMs >= kMenuChordMs ) {

    m_chordFired = true;
    if ( m_open ) {

      closeMenu();
    } else if ( screen >= 0 ) {

      m_screen = screen;
      strCopy( m_display, sizeof m_display, m_graph->nodes[screen].id );
      openMenu( t_nowMs );
    }
  }
  if ( m_open && m_waitRelease ) {

    m_waitRelease = down[BTN_PLUS] || down[BTN_MINUS];
  } else if ( m_open && !( down[BTN_PLUS] && down[BTN_MINUS] ) ) {

    keys( down, t_nowMs );  // not while both are held: that is the chord closing the menu
  }
  if ( m_open && t_nowMs - m_lastKeyMs >= kMenuIdleMs ) {

    closeMenu();
  }
  if ( !m_open && m_owned && !down[BTN_PLUS] && !down[BTN_MINUS] && !down[BTN_TRIG] ) {

    m_owned = false;
    buttonsSetOwned( false );
  }
  if ( m_noteUntilMs && due( t_nowMs, m_noteUntilMs ) ) {

    m_noteUntilMs = 0;
  }
  memcpy( m_prev, down, sizeof m_prev );
}

bool menuShows( const char * t_node, scr_view_t * t_view ) {

  if ( !m_display[0] || !t_node || 0 != strcmp( m_display, t_node ) ) {

    return false;
  }
  if ( m_open ) {

    t_view->mode      = SCR_VIEW_MENU;
    scr_menu_t * menu = &t_view->menu;
    uint8_t      count  = PAGE_INFO == m_page ? kInfoRows : m_count;
    uint8_t      cursor = PAGE_INFO == m_page ? m_infoCursor : m_cursor;
    int          start  = cursor - kScrMenuRows / 2;
    start               = start > count - kScrMenuRows ? count - kScrMenuRows : start;
    start               = start < 0 ? 0 : start;
    menu->count         = (uint8_t)( count - start < kScrMenuRows ? count - start : kScrMenuRows );
    menu->cursor        = (uint8_t)( cursor - start );
    menu->editing       = m_editing;
    for ( uint8_t k = 0; k < menu->count; ++k ) {

      uint8_t i = (uint8_t)( start + k );
      if ( PAGE_INFO == m_page ) {

        infoRow( i, &menu->rows[k] );
      } else {

        itemRow( &m_items[i], m_editing && i == m_cursor, &menu->rows[k] );
      }
    }
    return true;
  }
  if ( m_noteUntilMs ) {

    t_view->mode = SCR_VIEW_NOTE;
    strCopy( t_view->note, sizeof t_view->note, m_note );
    return true;
  }
  return false;
}

bool menuTakeSet( menu_set_t * t_out ) {

  if ( !m_queued ) {

    return false;
  }
  *t_out = m_queue[0];
  memmove( m_queue, m_queue + 1, ( kMenuSetQueue - 1 ) * sizeof m_queue[0] );
  m_queued--;
  return true;
}
