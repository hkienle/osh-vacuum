// is31fl3741.c – RGB LED matrix 13 × 9 (Adafruit 5201 with the Lumissil IS31FL3741), PLAN §5 "native drivers": shows
// a level as a bar, a color, text, a number or an icon on 117 RGB pixels. Text that fits stands still (numbers such
// as "23.5" or "40 %" use a compact 3 × 5 font), longer text scrolls. Number shows up to three digits 7 pixels tall;
// Icon one of the screens' symbols (services/screens.h) drawn for 9 × 9 pixels, the battery filled to the level.
//
// Chip (datasheet IS31FL3741A rev. D): 351 LEDs in 9 scan rows (SW1–SW9) × 39 current sinks (CS1–CS39). Registers
// are paged behind the command register 0xFD, which takes one write after 0xFE was written 0xC5. Page 0 / 1: PWM
// per LED (180 + 171 bytes; rows SW1–SW6 of CS1–CS30, then SW7–SW9 of CS1–CS30 and CS31–CS39 of every row), page
// 2 / 3: scaling (peak current) per LED in the same order, page 4: configuration 0x00 (SWS 0000 = 9 scan rows,
// SSD bit 0 = normal operation), global current 0x01, reset 0x3F (write 0xAE). 0xFC reads the 8-bit slave address.
//
// Pixel map of the Adafruit board (Adafruit_IS31FL3741_QT::drawPixel, default colour order BGR): logical row y is
// scan row kRowMap[y]; pixel x of scan row r starts at LED 3 × (x + (x < 10 ? 10 r : 80 + 3 r)); its three LEDs
// are B, G, R, except in odd columns and column 12, where the order is rotated (G, R, B).
//
// Current: 3V3_EXT feeds every Qwiic device and is limited to about 0.3 A. The board's R_ISET is 2.2 kΩ (R1 on
// Adafruit's schematic), so one sink carries I_OUT = 383 / 2.2 kΩ × GCC / 256 × SL / 256 (datasheet formula 3).
// With full scaling and GCC = kGcc (24) that is 16.3 mA while the LED's row is scanned, which is 32 of 324 µs (duty
// 1/10.1). Every frame is estimated before it is sent: average Σ PWM/256 × 16.3 mA / 10.1 at most 100 mA and the
// busiest row (all of its sinks at once) at most 250 mA, otherwise the whole frame is dimmed. All 351 LEDs at full
// white would need 564 mA on average; the limiter dims that frame to 18 %. Brightness (default 50 %) scales the
// colours first. At 3.3 V the green and blue LEDs get less than I_OUT (little headroom), so real currents are lower.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "graph/runtime.h"
#include "nodes/nodes.h"
#include "services/gfx.h"
#include "services/i2cbus.h"

enum { IN_LEVEL, IN_COLOR, IN_TEXT, IN_ON };
enum { MODE_BAR, MODE_TEXT, MODE_FILL, MODE_NUMBER, MODE_ICON };
enum { ICON_BATTERY = 0 };

enum {
  kW          = 13,
  kH          = 9,
  kLeds       = 351,  // 117 pixels × 3
  kPage0Bytes = 180,  // PWM / scaling registers on the first page of a pair, the rest (171) on the second
  kChunk      = 30,   // register bytes per write (one SW row of CS1–CS30), plus the register address
  kRegConfig  = 0x00,
  kRegGcc     = 0x01,
  kRegReset   = 0x3F,
  kRegId      = 0xFC,
  kRegPage    = 0xFD,
  kRegUnlock  = 0xFE,
  kUnlockKey  = 0xC5,
  kResetKey   = 0xAE,
  kPagePwm    = 0,
  kPageScale  = 2,
  kPageFunc   = 4,
  kConfigRun  = 0x01,  // SWS 0000 (SW1–SW9), LGC 0, OSDE 00, SSD 1
  kConfigOff  = 0x00,  // software shutdown: every sink off
  kGcc        = 24,
  kWriteMinMs = 40,    // at most 25 frames per second
};

static const float   kSinkMa      = 383.0f / 2.2f * kGcc / 256.0f * 255.0f / 256.0f;  // I_OUT at full scaling, mA
static const float   kDuty        = 32.0f / 324.0f;                                   // share of time a row is lit
static const float   kAvgBudgetMa = 100.0f;
static const float   kRowBudgetMa = 250.0f;
static const uint8_t kRowMap[kH]  = { 8, 5, 4, 3, 2, 1, 0, 7, 6 };

static const char kDescriptor[] = CZ_JSON( {
  "name": "RGB matrix 13×9",
  "category": "device",
  "summary": "Shows a level, a color, text, a number or an icon on the 13 × 9 RGB LED matrix.",
  "info": "Short text and numbers such as 23.5 or 40 % stand still, longer text scrolls. Crowded, bright pictures are dimmed automatically so the Qwiic supply is not overloaded.",
  "driver": {
    "id": "is31fl3741", "version": "1.0.0", "kind": "light", "vendor": "Lumissil",
    "links": { "product": "https://www.adafruit.com/product/5201",
               "datasheet": "https://www.lumissil.com/assets/pdf/core/IS31FL3741A_DS.pdf" },
    "i2c": { "addr": [ "0x30", "0x31", "0x32", "0x33" ], "current_ma": 100 }
  },
  "dashboard": { "widget": "display" },
  "inputs": [
    { "id": "level", "name": "Level", "type": "num", "unit": "%", "range": [ 0, 100 ], "default": 100,
      "info": "Bar: how far the bar reaches. Color: how bright the color is. Battery icon: how full it is." },
    { "id": "color", "name": "Color", "type": "color", "param": "color" },
    { "id": "text", "name": "Text", "type": "text", "param": "text" },
    { "id": "on", "name": "On", "type": "bool", "default": true }
  ],
  "params": [
    { "id": "mode", "name": "Show", "type": "enum", "default": "bar",
      "options": [ { "v": "bar", "label": "Level as bar" }, { "v": "text", "label": "Text" },
                   { "v": "fill", "label": "Color" }, { "v": "number", "label": "Number" },
                   { "v": "icon", "label": "Icon" } ],
      "info": "Number: the number at the start of Text, rounded, up to three digits." },
    { "id": "color", "name": "Color", "type": "color", "default": "#FF5A00" },
    { "id": "text", "name": "Text", "type": "text", "default": "Hi", "show_if": { "param": "mode", "is": [ "text", "number" ] } },
    { "id": "icon", "name": "Icon", "type": "enum", "default": "warning", "show_if": { "param": "mode", "is": "icon" },
      "options": [ { "v": "battery", "label": "Battery" }, { "v": "temperature", "label": "Temperature" },
                   { "v": "warning", "label": "Warning" }, { "v": "fan", "label": "Fan" }, { "v": "light", "label": "Light" },
                   { "v": "check", "label": "Check" }, { "v": "lock", "label": "Lock" } ] },
    { "id": "speed", "name": "Scroll speed", "type": "enum", "default": "normal",
      "options": [ { "v": "slow", "label": "Slow" }, { "v": "normal", "label": "Normal" },
                   { "v": "fast", "label": "Fast" } ],
      "show_if": { "param": "mode", "is": "text" }, "info": "Only text that does not fit scrolls." },
    { "id": "background", "name": "Background", "type": "color", "default": "#000000", "expert": true,
      "info": "Color of the pixels the bar or the text does not light." },
    { "id": "brightness", "name": "Brightness", "type": "num", "default": 50, "min": 0, "max": 100, "step": 1,
      "unit": "%", "setting": true },
    { "id": "flip", "name": "Upside down", "type": "bool", "default": false,
      "info": "Turns the picture around when the matrix is mounted the other way up." },
    { "id": "addr", "name": "I2C address", "type": "addr", "default": "0x30",
      "options": [ { "v": "0x30", "label": "0x30" }, { "v": "0x31", "label": "0x31" }, { "v": "0x32", "label": "0x32" },
                   { "v": "0x33", "label": "0x33" } ],
      "rebuild": true, "expert": true, "info": "Set by the solder jumpers A0 and A1 on the back of the board." },
    { "id": "mux_ch", "name": "Multiplexer channel", "type": "enum", "default": -1,
      "options": [ { "v": -1, "label": "None" }, { "v": 0, "label": "Channel 0" }, { "v": 1, "label": "Channel 1" },
                   { "v": 2, "label": "Channel 2" }, { "v": 3, "label": "Channel 3" } ],
      "rebuild": true, "expert": true,
      "info": "Only with an I2C multiplexer in the configuration: the channel the device is plugged into." }
  ],
  "resources": [ "i2c:{mux_ch}:{addr}" ]
} );

static const char * const kModes[]  = { "bar", "text", "fill", "number", "icon", NULL };
static const char * const kIcons[]  = { "battery", "temperature", "warning", "fan", "light", "check", "lock", NULL };
static const char * const kSpeeds[] = { "slow", "normal", "fast", NULL };
static const uint8_t      kSpeedPx[] = { 4, 8, 16 };  // scroll speed in pixels per second

// What the matrix shows, captured by the control task. Plain data (no pointers, padding zeroed) so it can be
// compared with memcmp and carried to a new graph with the node state.
typedef struct {
  char     text[kTextMax + 1];
  uint32_t color;
  uint32_t background;
  float    level;       // 0–100
  int16_t  textX;       // text: column of the first glyph (scrolling moves it left)
  int16_t  number;      // number: the value shown (-99…999)
  bool     hasNumber;   // number: the text starts with a number (else "--")
  uint8_t  icon;        // icon: index into kIcons
  uint8_t  mode;
  uint8_t  brightness;  // %
  bool     lit;         // inputs valid and `on`: otherwise the matrix is dark
  bool     compact;     // text in the 3 × 5 font
  bool     flip;
} scene_t;

typedef struct {
  uint8_t  addr;
  int8_t   muxCh;
  uint32_t scrollFrom;   // control: node time the current text started scrolling
  scene_t  scene;        // control: what to show (io copies it under the runtime lock)
  uint8_t  sent[kLeds];  // io: PWM registers as last written
  bool     sentValid;
} matrix_t;

typedef struct {
  uint8_t px[kH][kW][3];  // R, G, B
} frame_t;

// ---------------------------------------------------------------- text layout

// Compact 3 × 5 glyphs (column bitmaps, LSB = top row) for numbers such as "-4.5", "40 %", "12:30" or "21°".
typedef struct {
  char    c;
  uint8_t width;
  uint8_t cols[3];
} small_glyph_t;

static const small_glyph_t kSmall[] = {
  { '0', 3, { 0x1F, 0x11, 0x1F } }, { '1', 3, { 0x12, 0x1F, 0x10 } }, { '2', 3, { 0x1D, 0x15, 0x17 } },
  { '3', 3, { 0x15, 0x15, 0x1F } }, { '4', 3, { 0x07, 0x04, 0x1F } }, { '5', 3, { 0x17, 0x15, 0x1D } },
  { '6', 3, { 0x1F, 0x15, 0x1D } }, { '7', 3, { 0x01, 0x01, 0x1F } }, { '8', 3, { 0x1F, 0x15, 0x1F } },
  { '9', 3, { 0x17, 0x15, 0x1F } }, { '-', 3, { 0x04, 0x04, 0x04 } }, { '%', 3, { 0x19, 0x04, 0x13 } },
  { '+', 3, { 0x04, 0x0E, 0x04 } }, { '.', 1, { 0x10 } },             { ',', 1, { 0x10 } },
  { ':', 1, { 0x0A } },             { ' ', 1, { 0x00 } },             { (char)kTextDegree, 2, { 0x03, 0x03 } },
};

static const small_glyph_t * smallGlyph( char t_c ) {

  for ( size_t k = 0; k < sizeof kSmall / sizeof kSmall[0]; ++k ) {

    if ( kSmall[k].c == t_c ) {

      return &kSmall[k];
    }
  }
  return NULL;
}

// Width in pixels of t_text in the compact font, -1 if a character has no compact glyph.
static int smallWidth( const char * t_text ) {

  int w = 0;
  for ( const char * c = t_text; *c; ++c ) {

    const small_glyph_t * g = smallGlyph( *c );
    if ( !g ) {

      return -1;
    }
    w += g->width + 1;
  }
  return w ? w - 1 : 0;
}

// Width in pixels of t_text in the 5 × 7 font.
static int bigWidth( const char * t_text ) {

  int n = (int)strlen( t_text );
  return n ? n * kGfxCharW - 1 : 0;
}

// Where the text starts at node time t_ms: centred when it fits, otherwise entering from the right, leaving on the
// left, and again.
static void layoutText( scene_t * t_sc, uint32_t t_elapsedMs, uint8_t t_speed ) {

  int big   = bigWidth( t_sc->text );
  int small = smallWidth( t_sc->text );
  t_sc->compact = big > kW && small >= 0 && small <= kW;
  int w         = t_sc->compact ? small : big;
  if ( w <= kW ) {

    t_sc->textX = (int16_t)( ( kW - w ) / 2 );
    return;
  }
  uint32_t period = (uint32_t)( w + kW );
  uint32_t step   = (uint32_t)( (uint64_t)t_elapsedMs * t_speed / 1000u ) % period;
  t_sc->textX     = (int16_t)( kW - (int)step );
}

// ---------------------------------------------------------------- control task

static void captureScene( node_ctx_t * t_n, matrix_t * t_s, scene_t * t_out ) {

  memset( t_out, 0, sizeof *t_out );
  t_out->mode       = (uint8_t)nodeEnumIndex( t_n, "mode", kModes, MODE_BAR );
  t_out->color      = inColor( t_n, IN_COLOR );
  t_out->background = paramColor( t_n, "background" );
  t_out->brightness = (uint8_t)lroundf( nodeClamp( paramNum( t_n, "brightness" ), 0, 100 ) );
  t_out->flip       = paramBool( t_n, "flip" );
  bool on           = inValid( t_n, IN_ON ) && inBool( t_n, IN_ON ) && inValid( t_n, IN_COLOR );
  if ( MODE_TEXT == t_out->mode ) {

    t_out->lit = on && inValid( t_n, IN_TEXT );
    strCopy( t_out->text, sizeof t_out->text, t_out->lit ? inText( t_n, IN_TEXT ) : "" );
    if ( 0 != strcmp( t_out->text, t_s->scene.text ) ) {

      t_s->scrollFrom = tickMs( t_n );  // new text starts from the right edge
    }
    int speed = nodeEnumIndex( t_n, "speed", kSpeeds, 1 );
    layoutText( t_out, tickMs( t_n ) - t_s->scrollFrom, kSpeedPx[speed] );
    return;
  }
  if ( MODE_NUMBER == t_out->mode ) {

    t_out->lit         = on && inValid( t_n, IN_TEXT );
    const char * text  = t_out->lit ? inText( t_n, IN_TEXT ) : "";
    char *       end   = NULL;
    double       v     = strtod( text, &end );
    t_out->hasNumber   = end != text && isfinite( v );
    t_out->number      = t_out->hasNumber ? (int16_t)lround( v < -99 ? -99 : v > 999 ? 999 : v ) : 0;
    return;
  }
  if ( MODE_ICON == t_out->mode ) {

    t_out->lit   = on;
    t_out->icon  = (uint8_t)nodeEnumIndex( t_n, "icon", kIcons, 2 );
    t_out->level = inValid( t_n, IN_LEVEL ) ? nodeClamp( inNum( t_n, IN_LEVEL ), 0, 100 ) : 100;
    return;
  }
  t_out->lit   = on && inValid( t_n, IN_LEVEL );
  t_out->level = t_out->lit ? nodeClamp( inNum( t_n, IN_LEVEL ), 0, 100 ) : 0;
}

static void matrixTick( node_ctx_t * t_n ) {

  matrix_t * s = t_n->state;
  scene_t    sc;
  captureScene( t_n, s, &sc );
  if ( 0 != memcmp( &sc, &s->scene, sizeof sc ) ) {

    s->scene            = sc;
    t_n->ioWritePending = true;
  }
}

static err_t matrixInit( node_ctx_t * t_n ) {

  matrix_t * s      = t_n->state;
  s->addr           = (uint8_t)paramNum( t_n, "addr" );
  s->muxCh          = (int8_t)paramNum( t_n, "mux_ch" );
  s->scene.mode     = 0xFF;  // differs from any captured scene: the first tick queues a write
  t_n->ioEveryMs    = 0;     // nothing to read; the scheduler's idle probe notices an unplug
  t_n->ioWriteMinMs = kWriteMinMs;
  nodeSetState( t_n, NODE_INIT, NULL );
  return ERR_OK;
}

// ---------------------------------------------------------------- rendering (io task)

static uint8_t channel( uint32_t t_rgb, int t_shift, float t_k ) {

  return (uint8_t)lroundf( (float)( ( t_rgb >> t_shift ) & 0xFF ) * t_k );
}

static void paint( frame_t * t_f, int t_x, int t_y, uint32_t t_rgb, float t_k ) {

  if ( t_x < 0 || t_y < 0 || t_x >= kW || t_y >= kH ) {

    return;
  }
  t_f->px[t_y][t_x][0] = channel( t_rgb, 16, t_k );
  t_f->px[t_y][t_x][1] = channel( t_rgb, 8, t_k );
  t_f->px[t_y][t_x][2] = channel( t_rgb, 0, t_k );
}

static void fillAll( frame_t * t_f, uint32_t t_rgb, float t_k ) {

  for ( int y = 0; y < kH; ++y ) {

    for ( int x = 0; x < kW; ++x ) {

      paint( t_f, x, y, t_rgb, t_k );
    }
  }
}

// The bar fills t_level percent of the columns from the left; the last column is dimmed by its share.
static void renderBar( frame_t * t_f, const scene_t * t_sc ) {

  float lit = t_sc->level / 100.0f * (float)kW;
  for ( int x = 0; x < kW; ++x ) {

    float part = nodeClamp( lit - (float)x, 0, 1 );
    for ( int y = 0; y < kH; ++y ) {

      paint( t_f, x, y, part > 0 ? t_sc->color : t_sc->background, part > 0 ? part : 1.0f );
    }
  }
}

static void drawColumn( frame_t * t_f, int t_x, int t_top, uint8_t t_bits, int t_rows, uint32_t t_rgb ) {

  for ( int row = 0; row < t_rows; ++row ) {

    if ( t_bits & ( 1u << row ) ) {

      paint( t_f, t_x, t_top + row, t_rgb, 1.0f );
    }
  }
}

static void renderText( frame_t * t_f, const scene_t * t_sc ) {

  fillAll( t_f, t_sc->background, 1.0f );
  int x = t_sc->textX;
  for ( const char * c = t_sc->text; *c && x < kW; ++c ) {

    if ( t_sc->compact ) {

      const small_glyph_t * g = smallGlyph( *c );
      for ( int col = 0; g && col < g->width; ++col ) {

        drawColumn( t_f, x + col, 2, g->cols[col], 5, t_sc->color );  // rows 2–6
      }
      x += ( g ? g->width : 0 ) + 1;
      continue;
    }
    const uint8_t * cols = gfxGlyph( *c );
    for ( int col = 0; col < 5; ++col ) {

      drawColumn( t_f, x + col, 1, cols[col], 7, t_sc->color );  // rows 1–7
    }
    x += kGfxCharW;
  }
}

// Digits 3 × 7 (column bitmaps, LSB = top row) for Number, and the minus sign.
static const uint8_t kTall[11][3] = {
  { 0x7F, 0x41, 0x7F }, { 0x42, 0x7F, 0x40 }, { 0x79, 0x49, 0x4F }, { 0x49, 0x49, 0x7F }, { 0x0F, 0x08, 0x7F },
  { 0x4F, 0x49, 0x79 }, { 0x7F, 0x49, 0x79 }, { 0x01, 0x01, 0x7F }, { 0x7F, 0x49, 0x7F }, { 0x4F, 0x49, 0x7F },
  { 0x08, 0x08, 0x08 },
};

static void renderNumber( frame_t * t_f, const scene_t * t_sc ) {

  fillAll( t_f, t_sc->background, 1.0f );
  char text[8];
  snprintf( text, sizeof text, t_sc->hasNumber ? "%d" : "--", t_sc->hasNumber ? t_sc->number : 0 );
  int n = (int)strlen( text );
  int x = ( kW - ( 4 * n - 1 ) ) / 2;
  for ( int k = 0; k < n; ++k, x += 4 ) {

    const uint8_t * cols = kTall['-' == text[k] ? 10 : text[k] - '0'];
    for ( int col = 0; col < 3; ++col ) {

      drawColumn( t_f, x + col, 1, cols[col], 7, t_sc->color );  // rows 1–7
    }
  }
}

// The screens' symbols for 9 × 9 pixels (row bitmaps, bit 8 = left column), in the order of kIcons.
static const uint16_t kIcon9[7][9] = {
  { 0x000, 0x000, 0x1FE, 0x103, 0x103, 0x103, 0x1FE, 0x000, 0x000 },  // battery (filled to the level)
  { 0x010, 0x028, 0x028, 0x028, 0x038, 0x07C, 0x07C, 0x07C, 0x038 },  // temperature
  { 0x010, 0x028, 0x028, 0x054, 0x054, 0x092, 0x082, 0x111, 0x1FF },  // warning
  { 0x0C0, 0x0E2, 0x066, 0x038, 0x028, 0x038, 0x0CC, 0x08E, 0x006 },  // fan
  { 0x038, 0x044, 0x082, 0x082, 0x082, 0x044, 0x038, 0x038, 0x010 },  // light
  { 0x000, 0x001, 0x003, 0x006, 0x10C, 0x198, 0x0F0, 0x060, 0x000 },  // check
  { 0x038, 0x044, 0x044, 0x044, 0x1FF, 0x1FF, 0x1EF, 0x1FF, 0x1FF },  // lock
};

static void renderIcon( frame_t * t_f, const scene_t * t_sc ) {

  fillAll( t_f, t_sc->background, 1.0f );
  const int x0 = ( kW - 9 ) / 2;
  for ( int y = 0; y < 9; ++y ) {

    for ( int x = 0; x < 9; ++x ) {

      if ( kIcon9[t_sc->icon][y] & ( 0x100u >> x ) ) {

        paint( t_f, x0 + x, y, t_sc->color, 1.0f );
      }
    }
  }
  if ( ICON_BATTERY == t_sc->icon ) {  // the inside, columns 1–6 of rows 3–5, filled from the left

    float lit = t_sc->level / 100.0f * 6.0f;
    for ( int x = 0; x < 6; ++x ) {

      float part = nodeClamp( lit - (float)x, 0, 1 );
      for ( int y = 3; part > 0 && y <= 5; ++y ) {

        paint( t_f, x0 + 1 + x, y, t_sc->color, part );
      }
    }
  }
}

static void flip180( frame_t * t_f ) {

  for ( int k = 0; k < kW * kH / 2; ++k ) {

    uint8_t * a = t_f->px[k / kW][k % kW];
    uint8_t * b = t_f->px[kH - 1 - k / kW][kW - 1 - k % kW];
    for ( int c = 0; c < 3; ++c ) {

      uint8_t t = a[c];
      a[c]      = b[c];
      b[c]      = t;
    }
  }
}

static void render( frame_t * t_f, const scene_t * t_sc ) {

  memset( t_f, 0, sizeof *t_f );
  if ( !t_sc->lit ) {

    return;
  }
  switch ( t_sc->mode ) {

    case MODE_TEXT: renderText( t_f, t_sc ); break;
    case MODE_FILL: fillAll( t_f, t_sc->color, t_sc->level / 100.0f ); break;
    case MODE_NUMBER: renderNumber( t_f, t_sc ); break;
    case MODE_ICON: renderIcon( t_f, t_sc ); break;
    default: renderBar( t_f, t_sc ); break;
  }
  if ( t_sc->flip ) {

    flip180( t_f );
  }
}

// First of the three LEDs of pixel t_x, t_y and the offsets of its red, green and blue LED (Adafruit's QT map).
static uint16_t pixelLed( int t_x, int t_y, uint8_t t_offs[3] ) {

  int  r       = kRowMap[t_y];
  bool rotated = ( t_x & 1 ) || 12 == t_x;
  t_offs[0]    = rotated ? 1 : 2;  // red
  t_offs[1]    = rotated ? 0 : 1;  // green
  t_offs[2]    = rotated ? 2 : 0;  // blue
  return (uint16_t)( 3 * ( t_x + ( t_x < 10 ? 10 * r : 80 + 3 * r ) ) );
}

// PWM register values of a frame, brightness applied (t_k = 0…1).
static void toLeds( const frame_t * t_f, float t_k, uint8_t t_leds[kLeds] ) {

  for ( int y = 0; y < kH; ++y ) {

    for ( int x = 0; x < kW; ++x ) {

      uint8_t  offs[3];
      uint16_t led = pixelLed( x, y, offs );
      for ( int c = 0; c < 3; ++c ) {

        t_leds[led + offs[c]] = (uint8_t)lroundf( (float)t_f->px[y][x][c] * t_k );
      }
    }
  }
}

// Scan row (0–8) of LED t_led in register order: SW rows of 30 sinks first, then CS31–CS39 of each row.
static int ledRow( int t_led ) { return t_led < 270 ? t_led / 30 : ( t_led - 270 ) / 9; }

// Dims the frame as a whole if its estimated current exceeds a budget (see the top of the file).
static void limitCurrent( uint8_t t_leds[kLeds] ) {

  uint32_t rows[kH] = { 0 };
  uint32_t total    = 0;
  for ( int k = 0; k < kLeds; ++k ) {

    rows[ledRow( k )] += t_leds[k];
    total += t_leds[k];
  }
  uint32_t busiest = 0;
  for ( int r = 0; r < kH; ++r ) {

    busiest = rows[r] > busiest ? rows[r] : busiest;
  }
  float avgMa = (float)total / 256.0f * kSinkMa * kDuty;
  float rowMa = (float)busiest / 256.0f * kSinkMa;
  float k     = fminf( 1.0f, fminf( avgMa > 0 ? kAvgBudgetMa / avgMa : 1.0f, rowMa > 0 ? kRowBudgetMa / rowMa : 1.0f ) );
  if ( k < 1.0f ) {

    for ( int j = 0; j < kLeds; ++j ) {

      t_leds[j] = (uint8_t)floorf( (float)t_leds[j] * k );
    }
  }
}

// ---------------------------------------------------------------- bus (io task)

static err_t regWrite( const matrix_t * t_s, uint8_t t_reg, uint8_t t_v ) {

  const uint8_t w[2] = { t_reg, t_v };
  return i2cbusXfer( t_s->muxCh, t_s->addr, w, sizeof w, NULL, 0 );
}

// Unlocks the command register for one write and points it at t_page.
static err_t selectPage( const matrix_t * t_s, uint8_t t_page ) {

  err_t err = regWrite( t_s, kRegUnlock, kUnlockKey );
  return ERR_OK == err ? regWrite( t_s, kRegPage, t_page ) : err;
}

static err_t writeChunk( const matrix_t * t_s, uint8_t t_reg, const uint8_t * t_data, size_t t_n ) {

  uint8_t w[kChunk + 1];
  w[0] = t_reg;
  memcpy( w + 1, t_data, t_n );
  return i2cbusXfer( t_s->muxCh, t_s->addr, w, t_n + 1, NULL, 0 );
}

// Bytes of page t_pair (0 or 1 of a page pair) and the first LED index it holds.
static size_t pageBytes( int t_pair ) { return t_pair ? kLeds - kPage0Bytes : kPage0Bytes; }
static size_t pageFirst( int t_pair ) { return t_pair ? kPage0Bytes : 0; }

// Writes the chunks of t_leds that differ from what the chip holds (all of them unless t_s->sentValid).
static err_t sendLeds( matrix_t * t_s, const uint8_t t_leds[kLeds] ) {

  for ( int pair = 0; pair < 2; ++pair ) {

    bool selected = false;
    for ( size_t reg = 0; reg < pageBytes( pair ); reg += kChunk ) {

      size_t at = pageFirst( pair ) + reg;
      size_t n  = pageBytes( pair ) - reg < kChunk ? pageBytes( pair ) - reg : kChunk;
      if ( t_s->sentValid && 0 == memcmp( &t_s->sent[at], &t_leds[at], n ) ) {

        continue;
      }
      err_t err = selected ? ERR_OK : selectPage( t_s, (uint8_t)( kPagePwm + pair ) );
      selected  = true;
      err       = ERR_OK == err ? writeChunk( t_s, (uint8_t)reg, &t_leds[at], n ) : err;
      if ( ERR_OK != err ) {

        t_s->sentValid = false;  // the chip holds a mix: the next write sends everything
        return err;
      }
      memcpy( &t_s->sent[at], &t_leds[at], n );
    }
  }
  t_s->sentValid = true;
  return ERR_OK;
}

// Every scaling register at full scale: the peak current is set by the global current alone.
static err_t fullScaling( const matrix_t * t_s ) {

  uint8_t ones[kChunk];
  memset( ones, 0xFF, sizeof ones );
  err_t err = ERR_OK;
  for ( int pair = 0; pair < 2 && ERR_OK == err; ++pair ) {

    err = selectPage( t_s, (uint8_t)( kPageScale + pair ) );
    for ( size_t reg = 0; reg < pageBytes( pair ) && ERR_OK == err; reg += kChunk ) {

      size_t n = pageBytes( pair ) - reg < kChunk ? pageBytes( pair ) - reg : kChunk;
      err      = writeChunk( t_s, (uint8_t)reg, ones, n );
    }
  }
  return err;
}

// The device answers 0xFC with its 8-bit slave address.
static err_t readId( int t_muxCh, uint8_t t_addr, uint8_t * t_id ) {

  const uint8_t reg = kRegId;
  return i2cbusXfer( t_muxCh, t_addr, &reg, 1, t_id, 1 );
}

static void describe( node_ctx_t * t_n, err_t t_err, uint8_t t_id ) {

  const matrix_t * s = t_n->state;
  node_err_t *     e = &t_n->ioErr;
  strCopy( e->seq, sizeof e->seq, "node" );
  strCopy( e->code, sizeof e->code, ERR_CHECK == t_err ? "check" : errName( t_err ) );
  if ( ERR_CHECK == t_err ) {

    snprintf( e->msg, sizeof e->msg, "0x%02X is not an IS31FL3741 (ID 0x%02X)", s->addr, t_id );
  }
  else {

    snprintf( e->msg, sizeof e->msg, "%s 0x%02X", ERR_NACK == t_err ? "no answer from" : "bus error at", s->addr );
  }
}

static scene_t takeScene( node_ctx_t * t_n ) {

  const matrix_t * s = t_n->state;
  runtimeLock();
  scene_t sc = s->scene;
  runtimeUnlock();
  return sc;
}

// Renders and sends the current scene. On failure the scene stays pending for the next write run.
static err_t show( node_ctx_t * t_n ) {

  matrix_t * s  = t_n->state;
  scene_t    sc = takeScene( t_n );
  frame_t    f;
  uint8_t    leds[kLeds];
  render( &f, &sc );
  toLeds( &f, (float)sc.brightness / 100.0f, leds );
  limitCurrent( leds );
  err_t err = sendLeds( s, leds );
  if ( ERR_OK != err ) {

    runtimeLock();
    t_n->ioWritePending = true;
    runtimeUnlock();
  }
  return err;
}

// Reset to power-on values, full scaling, the current picture, global current, then normal operation.
static err_t ioStart( node_ctx_t * t_n ) {

  matrix_t * s   = t_n->state;
  uint8_t    id  = 0;
  err_t      err = readId( s->muxCh, s->addr, &id );
  if ( ERR_OK == err && id != (uint8_t)( s->addr << 1 ) ) {

    err = ERR_CHECK;
  }
  err = ERR_OK == err ? selectPage( s, kPageFunc ) : err;
  err = ERR_OK == err ? regWrite( s, kRegReset, kResetKey ) : err;
  if ( ERR_OK == err ) {

    memset( s->sent, 0, sizeof s->sent );  // the reset cleared every PWM register
    s->sentValid = true;
  }
  err = ERR_OK == err ? fullScaling( s ) : err;
  err = ERR_OK == err ? show( t_n ) : err;
  err = ERR_OK == err ? selectPage( s, kPageFunc ) : err;
  err = ERR_OK == err ? regWrite( s, kRegGcc, kGcc ) : err;
  err = ERR_OK == err ? regWrite( s, kRegConfig, kConfigRun ) : err;
  if ( ERR_OK != err ) {

    s->sentValid = false;
    describe( t_n, err, id );
  }
  return err;
}

static err_t ioWrite( node_ctx_t * t_n ) {

  err_t err = show( t_n );
  if ( ERR_OK != err ) {

    describe( t_n, err, 0 );
  }
  return err;
}

// Software shutdown: every sink off, the picture stays in the registers until the next start resets them.
static void ioStop( node_ctx_t * t_n ) {

  const matrix_t * s = t_n->state;
  if ( ERR_OK == selectPage( s, kPageFunc ) ) {

    regWrite( s, kRegConfig, kConfigOff );
  }
}

// Presence check (hot plug): the address alone, on the node's segment, no data.
static err_t ioProbe( node_ctx_t * t_n ) {

  const matrix_t * s   = t_n->state;
  err_t            err = i2cbusXfer( s->muxCh, s->addr, NULL, 0, NULL, 0 );
  if ( ERR_OK != err ) {

    describe( t_n, err, 0 );
    strCopy( t_n->ioErr.seq, sizeof t_n->ioErr.seq, "probe" );
  }
  return err;
}

// The dashboard mirror: the scene as the viewer sees it (upright, before brightness and the current limiter).
static uint16_t matrixMirror( const node_ctx_t * t_n, uint32_t * t_px, uint16_t t_max, uint8_t * t_width ) {

  const matrix_t * s  = t_n->state;
  scene_t          sc = s->scene;  // the caller holds the runtime lock
  frame_t          f;
  uint16_t         n  = 0;
  sc.flip           = false;
  render( &f, &sc );
  for ( int y = 0; y < kH; ++y ) {

    for ( int x = 0; x < kW && n < t_max; ++x ) {

      const uint8_t * p = f.px[y][x];
      t_px[n++]         = (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
    }
  }
  *t_width = kW;
  return n;
}

// i2c.scan: a device at 0x30–0x33 whose ID register reads back its own address is an IS31FL3741 (reads only).
static bool matrixDetect( int t_muxCh, uint8_t t_addr ) {

  uint8_t id = 0;
  return ERR_OK == readId( t_muxCh, t_addr, &id ) && id == (uint8_t)( t_addr << 1 );
}

static const node_io_t kIo = {
  .start = ioStart, .write = ioWrite, .stop = ioStop, .probe = ioProbe,
};

const node_type_t g_node_is31fl3741 = {
  .type       = "is31fl3741",
  .rev        = 1,
  .descriptor = kDescriptor,
  .stateSize  = sizeof( matrix_t ),
  .init       = matrixInit,
  .tick       = matrixTick,
  .io         = &kIo,
  .detect     = matrixDetect,
  .mirror     = matrixMirror,
};
