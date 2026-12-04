// demo_counter.c – The logic example of the SDK: counts its steps, scales a number, labels the count and keeps the last
// count in the store across restarts. The "fault" input provokes the failures the device must survive: in wasm builds
// an endless loop, a read outside memory, too much time in delays and an error return; natively all return a range
// error.
#include <stdint.h>

#include "caznic_driver.h"
#include "cz_ports.h"

static int s_count;
static int s_writes;

int drv_init( void ) {

  int32_t last;
  s_count  = 0;
  s_writes = 0;
  if ( (int)sizeof last == cz_store_get( "last", &last, sizeof last ) ) {

    cz_out( CZ_OUT_LAST, (float)last );
  }
  else {

    cz_out_invalid( CZ_OUT_LAST );
  }
  cz_logf( "%s %s started", CZ_PACKAGE_ID, CZ_PACKAGE_VERSION );
  return CZ_OK;
}

int drv_write( void ) {

  s_writes++;
  cz_out( CZ_OUT_WRITES, (float)s_writes );
  return CZ_OK;
}

static int fault( void ) {

  int f = (int)cz_in( CZ_IN_FAULT );
#ifdef __wasm__
  switch ( f ) {

    case 1:
      for ( ;; ) {
      }
    case 2: return *(volatile int32_t *)0x30000;  // beyond the 128 kB of linear memory: a trap
    case 3:
      for ( int k = 0; k < 8; ++k ) {

        cz_delay_us( 20000 );  // 160 ms in imports, over the 150 ms of a poll
      }
      return CZ_OK;
    case 4: return CZ_ERR_RANGE;
    default: return CZ_OK;
  }
#else
  return f >= 1 && f <= 4 ? CZ_ERR_RANGE : CZ_OK;
#endif
}

int drv_poll( void ) {

  char prefix[CZ_TEXT_MAX];
  char label[CZ_TEXT_MAX];
  int  rc = fault();
  if ( rc ) {

    return rc;
  }
  s_count = cz_in_bool( CZ_IN_RESET ) ? 0 : s_count + 1;
  cz_param_text( CZ_PARAM_PREFIX, prefix, sizeof prefix );
  cz_fmt( label, sizeof label, "%s%d", prefix, s_count );
  cz_out( CZ_OUT_OUT, cz_in( CZ_IN_IN ) * cz_param( CZ_PARAM_GAIN ) );
  cz_out( CZ_OUT_COUNT, (float)s_count );
  cz_out_text( CZ_OUT_LABEL, label );
  cz_out_bool( CZ_OUT_EVEN, 0 == s_count % 2 );
  return CZ_OK;
}

void drv_stop( void ) {

  int32_t last = s_count;
  cz_store_set( "last", &last, sizeof last );
}
