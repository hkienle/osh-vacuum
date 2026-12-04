// proto.h – Request dispatch of the link protocol (PLAN §6.2–6.4): one JSON request per line, the request number
// "req" echoed in the response, results or errors with stable codes, sessions per link with control and heartbeat.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/err.h"
#include "cJSON.h"
#include "hal/hal.h"

enum {
  kProtoVersion     = 1,
  kSessionTimeoutMs = 3000,  // no request for this long = link lost (PLAN §6.1 heartbeat)
  kProtoMsgMax      = 160,
};

// One request being handled. Handlers read args and fill r (an empty object prepared by proto, replaceable with
// protoSetResult) or return an error with msg / details.
typedef struct {
  hal_link_t    link;
  const cJSON * args;     // the whole request object; "id" and other arguments sit beside "cmd"
  cJSON *       r;        // result
  cJSON *       details;  // error details (array), owned by the request
  char          msg[kProtoMsgMax];
} proto_req_t;

typedef err_t ( *proto_fn_t )( proto_req_t * t_req );

enum { PROTO_CONTROL = 1 };  // the command changes the device: only the controlling session may send it

typedef struct {
  const char * cmd;
  proto_fn_t   fn;
  uint8_t      flags;
} proto_cmd_t;

// Forgets sessions and extra command tables.
void protoInit( void );

// Adds a command table of the platform (the simulator's sim.* commands). At most four tables.
void protoAddCommands( const proto_cmd_t * t_cmds, size_t t_count );

// Link task: handles every complete request line of every link and ends sessions that went silent.
void protoStep( void );

// Handles one request line of a link and queues the response (also used by tests).
void protoHandleLine( hal_link_t t_link, const char * t_line, size_t t_len );

// ---------------------------------------------------------------- sessions

bool protoSessionActive( hal_link_t t_link );  // the link sent a request within kSessionTimeoutMs
int  protoControlLink( void );                 // link holding control, -1 when none
bool protoAnySession( void );

// hello: starts a session on the link; with t_control the link takes control (the previous holder gets a `session`
// event). Returns whether the link holds control now.
bool protoHello( hal_link_t t_link, bool t_control );

// ---------------------------------------------------------------- helpers for handlers

// Sets msg (printf style) and returns t_err.
err_t protoFail( proto_req_t * t_req, err_t t_err, const char * t_fmt, ... ) __attribute__( ( format( printf, 3, 4 ) ) );

// Replaces the result (e.g. with an array). Takes ownership.
void protoSetResult( proto_req_t * t_req, cJSON * t_r );

// Sets the error details (array of problems). Takes ownership.
void protoSetDetails( proto_req_t * t_req, cJSON * t_details );

// Argument getters; on failure they set a bad_args message naming the argument and return false.
bool protoArgStr( proto_req_t * t_req, const char * t_key, const char ** t_out );
bool protoArgNum( proto_req_t * t_req, const char * t_key, double t_min, double t_max, double * t_out );
bool protoArgBool( proto_req_t * t_req, const char * t_key, bool * t_out );
bool protoArgX( proto_req_t * t_req, uint32_t * t_x );

// Optional variants: true (and *t_out unchanged) when the argument is absent.
bool protoOptStr( proto_req_t * t_req, const char * t_key, const char ** t_out );
bool protoOptNum( proto_req_t * t_req, const char * t_key, double t_min, double t_max, double * t_out );
bool protoOptBool( proto_req_t * t_req, const char * t_key, bool * t_out );

// Appends t_item to t_array if the array's printed size stays within t_budget bytes (*t_used is updated); otherwise
// deletes t_item and returns false. Keeps list results within one protocol line.
bool protoBudgetAdd( cJSON * t_array, cJSON * t_item, size_t t_budget, size_t * t_used );
