// gfx_main.c – The display screens for the app (proposal §3): scrRender compiled to WebAssembly, so the mirror of a
// display and the preview in the inspector show the pixels the device draws. One call: a view as the device sends it
// (scrViewToJson) and a display size in, one byte per pixel out.
#include <emscripten.h>
#include <stdint.h>
#include <string.h>

#include "cJSON.h"
#include "services/screens.h"

enum { kMaxW = 256, kMaxH = 128 };

static uint8_t    m_fb[kMaxW * kMaxH / 8];
static uint8_t    m_px[kMaxW * kMaxH];
static scr_view_t m_view;

// Renders t_json (a UTF-8 view) for a t_w × t_h display (height a multiple of 8). Returns the pixels, row by row, 1 =
// lit; NULL when the size is out of range or the JSON is not a view.
EMSCRIPTEN_KEEPALIVE const uint8_t * gfx_render( const char * t_json, uint32_t t_w, uint32_t t_h ) {

  if ( t_w < 8 || t_w > kMaxW || t_h < 8 || t_h > kMaxH || t_h % 8 ) {

    return NULL;
  }
  cJSON * json = cJSON_Parse( t_json );
  bool    ok   = json && scrViewFromJson( json, &m_view );
  cJSON_Delete( json );
  if ( !ok ) {

    return NULL;
  }
  gfx_fb_t fb = { .buf = m_fb, .width = (uint16_t)t_w, .height = (uint16_t)t_h };
  scrRender( &fb, &m_view );
  for ( uint32_t y = 0; y < t_h; ++y ) {

    for ( uint32_t x = 0; x < t_w; ++x ) {

      m_px[y * t_w + x] = gfxGetPixel( &fb, (int)x, (int)y ) ? 1 : 0;
    }
  }
  return m_px;
}

// The screen types a display of t_h pixels can show, as JSON: [{"id","name","slots":[…],"bar","labels"}], for the
// inspector. The returned text stays valid until the next call.
EMSCRIPTEN_KEEPALIVE const char * gfx_screens( uint32_t t_h ) {

  static char * s_text;
  cJSON_free( s_text );
  cJSON * list = cJSON_CreateArray();
  for ( uint8_t t = SCR_LINES; t < SCR_TYPE_COUNT; ++t ) {

    const scr_info_t * info = scrInfo( t );
    if ( !info || !scrFits( t, (uint16_t)t_h ) ) {

      continue;
    }
    cJSON * item = cJSON_CreateObject();
    cJSON_AddStringToObject( item, "id", info->id );
    cJSON_AddStringToObject( item, "name", info->name );
    cJSON * slots = cJSON_AddArrayToObject( item, "slots" );
    for ( uint8_t k = 0; k < info->slotCount; ++k ) {

      cJSON_AddItemToArray( slots, cJSON_CreateString( info->slots[k] ) );
    }
    if ( info->bar ) {

      cJSON_AddStringToObject( item, "bar", info->bar );
    }
    cJSON_AddNumberToObject( item, "labels", info->labels );
    cJSON_AddItemToArray( list, item );
  }
  s_text = cJSON_PrintUnformatted( list );
  cJSON_Delete( list );
  return s_text;
}
