// cmd_live.c – Live interaction (PLAN §6.3 "Live interaction"): sub.set, live.read, input.button, override.set,
// override.clear, safety.arm, safety.stop, safety.reset.
#include <string.h>

#include "caznic/limits.h"
#include "graph/runtime.h"
#include "link/cmds.h"
#include "link/telemetry.h"
#include "services/buttons.h"
#include "services/safety.h"

enum { kOverrideTtlDefault = 1000 };

// "ports" argument; absent means every port (NULL is read as "*" by telemetry).
static const cJSON * portsArg( proto_req_t * t_req ) { return cJSON_GetObjectItemCaseSensitive( t_req->args, "ports" ); }

static err_t cmdSub( proto_req_t * t_req ) {

  double hz = 10, sysHz = 2;
  bool   leds = false, disp = false;
  if ( !protoOptNum( t_req, "hz", 0, kValHzMaxUsb, &hz ) || !protoOptNum( t_req, "sys_hz", 0, kSysHzMax, &sysHz ) ||
       !protoOptBool( t_req, "leds", &leds ) || !protoOptBool( t_req, "disp", &disp ) ) {

    return ERR_BAD_ARGS;
  }
  return telemetrySubscribe( t_req->link, portsArg( t_req ), (uint32_t)hz, (uint32_t)sysHz, leds, disp, t_req->r,
                             t_req->msg, sizeof t_req->msg );
}

static err_t cmdRead( proto_req_t * t_req ) {

  return telemetryRead( portsArg( t_req ), t_req->r, t_req->msg, sizeof t_req->msg );
}

static err_t cmdButton( proto_req_t * t_req ) {

  const char * name;
  bool         down;
  hal_button_t btn;
  if ( !protoArgStr( t_req, "btn", &name ) || !protoArgBool( t_req, "down", &down ) ) {

    return ERR_BAD_ARGS;
  }
  if ( !buttonParse( name, &btn ) || BTN_BOOT == btn ) {

    return protoFail( t_req, ERR_BAD_ARGS, "\"btn\" must be \"trig\", \"plus\" or \"minus\"" );
  }
  return buttonsVirtual( btn, down );
}

static err_t cmdOverrideSet( proto_req_t * t_req ) {

  const char *  port;
  double        ttl   = kOverrideTtlDefault;
  const cJSON * value = cJSON_GetObjectItemCaseSensitive( t_req->args, "value" );
  if ( !protoArgStr( t_req, "port", &port ) || !protoOptNum( t_req, "ttl_ms", 1, kOverrideTtlMax, &ttl ) ) {

    return ERR_BAD_ARGS;
  }
  if ( !value ) {

    return protoFail( t_req, ERR_BAD_ARGS, "\"value\" is missing" );
  }
  err_t err = runtimeOverrideSet( port, value, (uint32_t)ttl );
  switch ( err ) {

    case ERR_NOT_FOUND: return protoFail( t_req, err, "No port \"%.40s\" in the running graph", port );
    case ERR_BAD_ARGS: return protoFail( t_req, err, "\"value\" does not fit the type of \"%.40s\"", port );
    case ERR_BUSY: return protoFail( t_req, err, "Too many ports are overridden at once (%d)", kMaxOverrides );
    default: return err;
  }
}

static err_t cmdOverrideClear( proto_req_t * t_req ) {

  const char * port = NULL;
  if ( !protoOptStr( t_req, "port", &port ) ) {

    return ERR_BAD_ARGS;
  }
  cJSON_AddBoolToObject( t_req->r, "cleared", runtimeOverrideClear( port ) );
  return ERR_OK;
}

static err_t cmdArm( proto_req_t * t_req ) {

  bool armed;
  if ( !protoArgBool( t_req, "armed", &armed ) ) {

    return ERR_BAD_ARGS;
  }
  safetyArm( armed );
  cJSON_AddBoolToObject( t_req->r, "armed", safetyArmed() );
  return ERR_OK;
}

static err_t cmdStop( proto_req_t * t_req ) {

  (void)t_req;
  safetyStop();
  return ERR_OK;
}

static err_t cmdReset( proto_req_t * t_req ) {

  err_t err = safetyReset();
  cJSON_AddStringToObject( t_req->r, "state", safetyStateName() );
  return err;
}

const proto_cmd_t g_cmdLive[] = {
  { "sub.set", cmdSub, 0 },
  { "live.read", cmdRead, 0 },
  { "input.button", cmdButton, PROTO_CONTROL },
  { "override.set", cmdOverrideSet, PROTO_CONTROL },
  { "override.clear", cmdOverrideClear, PROTO_CONTROL },
  { "safety.arm", cmdArm, PROTO_CONTROL },
  { "safety.stop", cmdStop, 0 },
  { "safety.reset", cmdReset, PROTO_CONTROL },
};
const size_t g_cmdLiveCount = sizeof g_cmdLive / sizeof g_cmdLive[0];
