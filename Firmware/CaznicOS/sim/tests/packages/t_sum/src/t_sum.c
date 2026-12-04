// t_sum.c – Test fixture of the code-block runtime (M23): sum = a + b every poll, polls counts the polls since
// drv_init. The same logic as ../t_sum.wat, compiled natively (CAZNIC_NATIVE_EXTRA) for the parity tests.
#include "caznic_driver.h"
#include "cz_ports.h"

static float m_polls;

int drv_init( void ) {

  m_polls = 0;
  return CZ_OK;
}

int drv_poll( void ) {

  cz_out( CZ_OUT_SUM, cz_in( CZ_IN_A ) + cz_in( CZ_IN_B ) );
  m_polls += 1;
  cz_out( CZ_OUT_POLLS, m_polls );
  return CZ_OK;
}
