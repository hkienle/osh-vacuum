// resources.c – Resource templates and conflict rules. Kinds: plain names ("motor", "uart:j40", "pin:io2"), LED
// ranges "led:<first>+<count>" (overlap = conflict), I2C addresses "i2c:<mux channel or -1>:<addr>" (the main bus
// segment is visible on every multiplexer channel, so a -1 claim conflicts with the same address on any channel) and
// SPI chip selects "spi:cs:io10" / "spi:cs:io2" (IO2 as chip select is also IO2 as a pin).
#include "graph/resources.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static void formatValue( const param_desc_t * t_d, const param_val_t * t_v, char * t_out, size_t t_size ) {

  if ( t_v->str && t_v->str[0] ) {

    strCopy( t_out, t_size, t_v->str );
  }
  else if ( PT_BOOL == t_d->type ) {

    strCopy( t_out, t_size, 0.0f != t_v->num ? "true" : "false" );
  }
  else {

    snprintf( t_out, t_size, "%g", (double)t_v->num );
  }
}

bool resourceExpand( const char * t_template, const node_desc_t * t_d, const param_val_t * t_vals, char * t_out,
                     size_t t_size ) {

  size_t len = 0;
  for ( const char * s = t_template; *s; ) {

    char         piece[kTextMax + 1] = { *s, 0 };
    const char * close               = '{' == *s ? strchr( s, '}' ) : NULL;
    if ( close ) {

      char name[kIdMax + 1] = { 0 };
      memcpy( name, s + 1, (size_t)( close - s - 1 ) < kIdMax ? (size_t)( close - s - 1 ) : kIdMax );
      int idx = paramIndex( t_d, name );
      if ( idx >= 0 ) {

        formatValue( &t_d->params[idx], &t_vals[idx], piece, sizeof piece );
      }
      s = close + 1;
    }
    else {

      s++;
    }
    size_t n = strlen( piece );
    if ( len + n >= t_size ) {

      return false;
    }
    memcpy( t_out + len, piece, n + 1 );
    len += n;
  }
  t_out[len] = 0;
  return true;
}

// ---------------------------------------------------------------- conflict rules

static bool parseLed( const char * t_s, int * t_first, int * t_count ) { return 2 == sscanf( t_s, "led:%d+%d", t_first, t_count ); }

static bool parseI2c( const char * t_s, int * t_ch, unsigned * t_addr ) { return 2 == sscanf( t_s, "i2c:%d:%x", t_ch, t_addr ); }

// IO2 under either of its names.
static bool isIo2( const char * t_s ) { return 0 == strcmp( t_s, "pin:io2" ) || 0 == strcmp( t_s, "spi:cs:io2" ); }

bool resourceConflict( const char * t_a, const char * t_b ) {

  int      fa, ca, fb, cb, cha, chb;
  unsigned aa, ab;
  if ( isIo2( t_a ) && isIo2( t_b ) ) {

    return true;
  }
  if ( parseLed( t_a, &fa, &ca ) && parseLed( t_b, &fb, &cb ) ) {

    return fa < fb + cb && fb < fa + ca;
  }
  if ( parseI2c( t_a, &cha, &aa ) && parseI2c( t_b, &chb, &ab ) ) {

    return aa == ab && ( cha == chb || cha < 0 || chb < 0 );
  }
  return 0 == strcmp( t_a, t_b );
}

// User-facing name of a resource ("Button TRIG", "I2C address 0x44 on channel 2").
static void describe( const char * t_res, char * t_out, size_t t_size ) {

  static const char * const kNames[][2] = { { "motor", "The motor" },
                                            { "brush", "The brush" },
                                            { "uart:j40", "The J40 UART" },
                                            { "pin:io2", "J40 pin IO2" },
                                            { "spi:cs:io10", "The J40 chip select IO10" },
                                            { "spi:cs:io2", "J40 pin IO2 (as chip select)" },
                                            { "statled", "The status LED" },
                                            { "battery", "The battery sensor" },
                                            { "ntc", "The temperature probe" } };
  int                       first, count, ch;
  unsigned                  addr;
  snprintf( t_out, t_size, "\"%s\"", t_res );
  for ( size_t k = 0; k < sizeof kNames / sizeof kNames[0]; ++k ) {

    if ( 0 == strcmp( kNames[k][0], t_res ) ) {

      strCopy( t_out, t_size, kNames[k][1] );
    }
  }
  if ( 0 == strncmp( t_res, "btn:", 4 ) ) {

    snprintf( t_out, t_size, "Button %s", t_res + 4 );
    for ( char * c = t_out + 7; *c; ++c ) {

      *c = (char)toupper( (unsigned char)*c );
    }
  }
  else if ( parseLed( t_res, &first, &count ) ) {

    snprintf( t_out, t_size, "LED pixels %d to %d", first, first + count - 1 );
  }
  else if ( parseI2c( t_res, &ch, &addr ) ) {

    snprintf( t_out, t_size, ch >= 0 ? "I2C address 0x%02X on channel %d" : "I2C address 0x%02X", addr, ch );
  }
}

static void add( problems_t * t_p, const char * t_rule, const char * t_node, const char * t_msg ) {

  problemSetWhere( problemsAdd( t_p, SEV_ERROR, t_rule, "%s", t_msg ), t_node, NULL, NULL );
}

// Rules for one I2C claim: reserved addresses and a channel without multiplexer.
static void checkI2c( const resource_t * t_r, int t_mux, problems_t * t_p ) {

  int      ch;
  unsigned addr;
  if ( !parseI2c( t_r->name, &ch, &addr ) ) {

    return;
  }
  if ( kInaAddr == addr ) {

    add( t_p, "resource", t_r->node, "Address 0x45 belongs to the on-board current sensor" );
  }
  if ( t_mux >= 0 && (unsigned)t_mux == addr ) {

    add( t_p, "resource", t_r->node, "This address is used by the I2C multiplexer" );
  }
  if ( ch >= 0 && t_mux < 0 ) {

    add( t_p, "i2c_mux", t_r->node, "A multiplexer channel is set, but the configuration has no multiplexer" );
  }
}

void resourcesCheck( const resource_t * t_list, uint16_t t_count, int t_mux, problems_t * t_problems ) {

  int pixels = 0;
  for ( uint16_t a = 0; a < t_count; ++a ) {

    int first, count;
    checkI2c( &t_list[a], t_mux, t_problems );
    if ( parseLed( t_list[a].name, &first, &count ) && first + count > pixels ) {

      pixels = first + count;
    }
    for ( uint16_t b = 0; b < a; ++b ) {

      if ( resourceConflict( t_list[a].name, t_list[b].name ) ) {

        char what[48], msg[96];
        describe( t_list[a].name, what, sizeof what );
        snprintf( msg, sizeof msg, "%s is already used by \"%s\"", what, t_list[b].node );
        add( t_problems, "resource", t_list[a].node, msg );
        break;
      }
    }
  }
  if ( pixels > kMaxLedPixels ) {

    char msg[64];
    snprintf( msg, sizeof msg, "LED strip longer than %d pixels (%d)", kMaxLedPixels, pixels );
    add( t_problems, "limits", NULL, msg );
  }
}
