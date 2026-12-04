// fake_is31fl3741.c – The IS31FL3741 register model (see fake_is31fl3741.h).
#include "fake_is31fl3741.h"

#include <string.h>

void fakeIs31PowerOn( fake_is31_t * t_d ) {

  uint8_t id = t_d->id;
  memset( t_d, 0, sizeof *t_d );
  t_d->id         = id;
  t_d->regs[4][2] = 0x55;  // pull-up / pull-down register
  t_d->pwmAtRun   = -1;
}

// 0xFE: the unlock; 0xFD: the page select it allows once.
static bool command( fake_is31_t * t_d, const uint8_t * t_w, size_t t_wn ) {

  if ( 0xFE == t_w[0] && t_wn >= 2 ) {

    t_d->unlocked = 0xC5 == t_w[1];
    return true;
  }
  if ( 0xFD == t_w[0] && t_wn >= 2 ) {

    if ( t_d->unlocked && t_w[1] <= 4 ) {

      t_d->page = t_w[1];
    }
    else {

      t_d->badSelects++;
    }
    t_d->unlocked = false;  // the lock closes after one write to 0xFD
    return true;
  }
  return false;
}

err_t fakeIs31Xfer( void * t_ctx, const uint8_t * t_w, size_t t_wn, uint8_t * t_r, size_t t_rn ) {

  fake_is31_t * d = t_ctx;
  if ( t_wn ) {

    d->ptr = t_w[0];
    if ( command( d, t_w, t_wn ) ) {

      return ERR_OK;
    }
    if ( 4 == d->page && t_wn >= 2 && 0x3F == t_w[0] && 0xAE == t_w[1] ) {

      int resets = d->resets + 1;
      fakeIs31PowerOn( d );
      d->resets = resets;
      d->page   = 4;
      return ERR_OK;
    }
    for ( size_t k = 1; k < t_wn; ++k ) {

      uint8_t reg = (uint8_t)( t_w[0] + k - 1 );
      if ( 4 == d->page && 0 == reg && ( t_w[k] & 1 ) && !( d->regs[4][0] & 1 ) && d->pwmAtRun < 0 ) {

        d->pwmAtRun = (int32_t)d->pwmWrites;
      }
      d->regs[d->page][reg] = t_w[k];
      d->pwmWrites += d->page <= 1;
    }
  }
  for ( size_t k = 0; k < t_rn; ++k ) {

    t_r[k] = 0xFC == d->ptr ? d->id : d->regs[d->page][d->ptr++];
  }
  return ERR_OK;
}
