// text_format.c – Format text: inserts a number into a template at every "{}" (PLAN §4.5 Color & Text), e.g.
// "{} rpm". An invalid number renders as "--". The result is cut at 32 characters.
#include <math.h>
#include <string.h>

#include "nodes/nodes.h"

enum { IN_VALUE };
enum { OUT_TEXT };

static const char kDescriptor[] = CZ_JSON( {
  "name": "Format text",
  "category": "color_text",
  "summary": "Turns a number into text for a display, e.g. \"{} rpm\".",
  "search": [ "text", "format", "number to text", "label", "display", "anzeige", "string" ],
  "inputs": [ { "id": "value", "name": "Value", "type": "num" } ],
  "outputs": [ { "id": "text", "name": "Text", "type": "text" } ],
  "params": [
    { "id": "template", "name": "Template", "type": "text", "default": "{}", "info": "{} is replaced by the value." },
    { "id": "decimals", "name": "Decimals", "type": "num", "default": 0, "min": 0, "max": 6, "step": 1 }
  ]
} );

static void formatTick( node_ctx_t * t_n ) {

  char         number[kTextMax + 1] = "--";
  char         out[kTextMax + 1]    = "";
  size_t       len                  = 0;
  float        v                    = inNum( t_n, IN_VALUE );
  const char * tpl                  = paramStr( t_n, "template" );
  if ( !isnan( v ) ) {

    valueFormatNum( v, (uint8_t)paramNum( t_n, "decimals" ), NULL, number, sizeof number );
  }
  for ( const char * s = tpl; *s && len < kTextMax; ) {

    bool         slot  = '{' == s[0] && '}' == s[1];
    const char * piece = slot ? number : s;
    size_t       n     = slot ? strlen( number ) : 1;
    n                  = n > kTextMax - len ? kTextMax - len : n;
    memcpy( out + len, piece, n );
    len += n;
    s += slot ? 2 : 1;
  }
  out[len] = 0;
  outText( t_n, OUT_TEXT, out );
}

const node_type_t g_node_format = {
  .type       = "format",
  .rev        = 1,
  .descriptor = kDescriptor,
  .tick       = formatTick,
};
