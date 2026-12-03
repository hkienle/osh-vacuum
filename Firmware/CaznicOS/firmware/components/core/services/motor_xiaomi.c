// motor_xiaomi.c – Motor protocol `xiaomi` (Xiaomi G-series ESC over UART 9600 8E1, PLAN §3.10). Placeholder until
// M15: the protocol is known to the motor node but not available, so a motor node selecting it reports `unsupported`.
#include "services/motor_proto.h"

static bool xiaomiStart( const motor_cfg_t * t_cfg ) {

  (void)t_cfg;
  return false;
}

static void xiaomiSet( float t_level ) { (void)t_level; }

static void xiaomiNone( void ) {}

const motor_proto_t g_motorXiaomi = {
  .id        = "xiaomi",
  .available = false,
  .start     = xiaomiStart,
  .set       = xiaomiSet,
  .idle      = xiaomiNone,
  .stop      = xiaomiNone,
  .armMs     = 0,
};
