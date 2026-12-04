#include "dev_display.h"

#include <stdlib.h>
#include <string.h>

#include "i2cbus.h"

extern const uint8_t g_font5x7[95][5];

static bool cmds( disp_t * t_d, const uint8_t * t_c, size_t t_n ) {

  uint8_t buf[33];
  buf[0] = 0x00;
  while ( t_n ) {

    size_t k = t_n > 32 ? 32 : t_n;
    memcpy( buf + 1, t_c, k );
    if ( !i2cWrite( t_d->addr, buf, k + 1, t_d->ch ) ) {

      return false;
    }
    t_c += k;
    t_n -= k;
  }
  return true;
}

static bool cmd1( disp_t * t_d, uint8_t t_c ) { return cmds( t_d, &t_c, 1 ); }

bool dispBegin( disp_t * t_d ) {

  if ( !t_d->fb ) {

    t_d->fb = calloc( 1, t_d->w * t_d->h / 8 );
    if ( !t_d->fb ) {

      return false;
    }
  }
  bool ok;
  if ( t_d->sh1107 ) {

    static const uint8_t init[] = { 0xAE, 0xD5, 0x51, 0x20, 0x81, 0x4F, 0xAD, 0x8A, 0xA0, 0xC0, 0xDC, 0x00,
                                    0xD3, 0x00, 0xD9, 0x22, 0xDB, 0x35, 0xA8, 0x7F, 0xA4, 0xA6 };
    ok = cmds( t_d, init, sizeof init );
  }
  else {

    uint8_t init[] = { 0xAE, 0xD5, 0x80, 0xA8, (uint8_t)( t_d->h - 1 ), 0xD3, 0x00, 0x40, 0x8D, 0x14, 0x20, 0x00,
                       0xA1, 0xC8, 0xDA, (uint8_t)( 64 == t_d->h ? 0x12 : 0x02 ), 0x81, 0xCF, 0xD9, 0xF1,
                       0xDB, 0x40, 0xA4, 0xA6, 0x2E };
    ok = cmds( t_d, init, sizeof init );
  }
  if ( !ok ) {

    return false;
  }
  dispClear( t_d );
  dispText( t_d, 0, 0, "osh-v2-test-firmware" );
  dispShow( t_d );
  return cmd1( t_d, 0xAF );
}

void dispClear( disp_t * t_d ) { memset( t_d->fb, 0, t_d->w * t_d->h / 8 ); }

void dispPixel( disp_t * t_d, int t_x, int t_y, bool t_on ) {

  if ( t_x < 0 || t_y < 0 || t_x >= t_d->w || t_y >= t_d->h ) {

    return;
  }
  uint8_t * b = &t_d->fb[( t_y / 8 ) * t_d->w + t_x];
  if ( t_on ) {

    *b |= (uint8_t)( 1 << ( t_y & 7 ) );
  }
  else {

    *b &= (uint8_t)~( 1 << ( t_y & 7 ) );
  }
}

void fontDraw( char t_c, void ( *t_px )( void *, int, int ), void * t_ctx, int t_x, int t_y ) {

  if ( t_c < 0x20 || t_c > 0x7E ) {

    t_c = '?';
  }
  const uint8_t * gl = g_font5x7[t_c - 0x20];
  for ( int cx = 0; cx < 5; ++cx ) {

    for ( int cy = 0; cy < 7; ++cy ) {

      if ( gl[cx] & ( 1 << cy ) ) {

        t_px( t_ctx, t_x + cx, t_y + cy );
      }
    }
  }
}

static void pxOn( void * t_ctx, int t_x, int t_y ) { dispPixel( (disp_t*)t_ctx, t_x, t_y, true ); }

void dispText( disp_t * t_d, int t_x, int t_y, const char * t_s ) {

  int x = t_x, y = t_y;
  for ( ; *t_s; ++t_s ) {

    if ( '\n' == *t_s || x + 5 > t_d->w ) {

      x = t_x;
      y += 8;
      if ( '\n' == *t_s ) {

        continue;
      }
    }
    if ( y + 7 > t_d->h ) {

      break;
    }
    fontDraw( *t_s, pxOn, t_d, x, y );
    x += 6;
  }
}

void dispTestPattern( disp_t * t_d ) {

  dispClear( t_d );
  for ( int x = 0; x < t_d->w; ++x ) {

    dispPixel( t_d, x, 0, true );
    dispPixel( t_d, x, t_d->h - 1, true );
    dispPixel( t_d, x, x * ( t_d->h - 1 ) / ( t_d->w - 1 ), true );
    dispPixel( t_d, x, ( t_d->h - 1 ) - x * ( t_d->h - 1 ) / ( t_d->w - 1 ), true );
  }
  for ( int y = 0; y < t_d->h; ++y ) {

    dispPixel( t_d, 0, y, true );
    dispPixel( t_d, t_d->w - 1, y, true );
  }
  dispText( t_d, 4, 4, "OSH V2" );
}

bool dispShow( disp_t * t_d ) {

  uint8_t buf[33];
  buf[0] = 0x40;
  int pages = t_d->h / 8;
  if ( !t_d->sh1107 ) {

    uint8_t win[] = { 0x21, 0, (uint8_t)( t_d->w - 1 ), 0x22, 0, (uint8_t)( pages - 1 ) };
    if ( !cmds( t_d, win, sizeof win ) ) {

      return false;
    }
    for ( int off = 0; off < t_d->w * pages; off += 32 ) {

      memcpy( buf + 1, t_d->fb + off, 32 );
      if ( !i2cWrite( t_d->addr, buf, 33, t_d->ch ) ) {

        return false;
      }
    }
    return true;
  }
  for ( int p = 0; p < pages; ++p ) {

    uint8_t pc[] = { (uint8_t)( 0xB0 + p ), 0x10, 0x00 };
    if ( !cmds( t_d, pc, sizeof pc ) ) {

      return false;
    }
    for ( int off = 0; off < t_d->w; off += 32 ) {

      memcpy( buf + 1, t_d->fb + p * t_d->w + off, 32 );
      if ( !i2cWrite( t_d->addr, buf, 33, t_d->ch ) ) {

        return false;
      }
    }
  }
  return true;
}

void dispContrast( disp_t * t_d, uint8_t t_v ) {

  uint8_t c[] = { 0x81, t_v };
  cmds( t_d, c, 2 );
}

void dispInvert( disp_t * t_d, bool t_on ) { cmd1( t_d, t_on ? 0xA7 : 0xA6 ); }
