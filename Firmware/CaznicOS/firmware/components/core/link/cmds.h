// cmds.h – The command tables of the link protocol (PLAN §6.3), one per group and file. proto.c dispatches through
// them; the simulator adds its own table with protoAddCommands.
#pragma once

#include <stddef.h>

#include "base/err.h"
#include "link/proto.h"

extern const proto_cmd_t g_cmdSys[];    // cmd_sys.c: hello, ping, sys.*
extern const size_t      g_cmdSysCount;
extern const proto_cmd_t g_cmdCfg[];    // cmd_cfg.c: catalog.get, cfg.*
extern const size_t      g_cmdCfgCount;
extern const proto_cmd_t g_cmdGraph[];  // cmd_graph.c: graph.*
extern const size_t      g_cmdGraphCount;
extern const proto_cmd_t g_cmdLive[];   // cmd_live.c: sub.set, live.read, input.button, override.*, safety.*
extern const size_t      g_cmdLiveCount;
extern const proto_cmd_t g_cmdI2c[];    // cmd_i2c.c: i2c.*
extern const size_t      g_cmdI2cCount;
extern const proto_cmd_t g_cmdDrv[];    // cmd_drv.c: drv.*
extern const size_t      g_cmdDrvCount;
extern const proto_cmd_t g_cmdXfer[];   // cmd_xfer.c: xfer.*
extern const size_t      g_cmdXferCount;
extern const proto_cmd_t g_cmdValues[]; // setvals.c: values.*, hw.*
extern const size_t      g_cmdValuesCount;
extern const proto_cmd_t g_cmdJ40[];    // cmd_j40.c: spi.xfer, uart.xfer
extern const size_t      g_cmdJ40Count;

// Takes the staged upload named by the argument "x" (consuming commands). *t_text is a terminated memAlloc block.
// Configurations: at most kMaxConfigBytes, else too_large (each consumer keeps its own cap, M23 contract §2.8).
err_t cmdTakeDocument( proto_req_t * t_req, char ** t_text, size_t * t_len );

// As cmdTakeDocument with another cap (manifests: kMaxDriverBytes).
err_t cmdTakeDocumentMax( proto_req_t * t_req, size_t t_max, char ** t_text, size_t * t_len );

// Takes upload t_x (already parsed, e.g. the "wasm" argument) with a cap; reports the failure like cmdTakeDocument.
err_t cmdTakeUpload( proto_req_t * t_req, uint32_t t_x, size_t t_max, char ** t_text, size_t * t_len );

// Starts the command's problem list (32 entries, shared by all commands: call once per command, link task only).
void cmdProblemsInit( problems_t * t_list );

// Problem list → error details (with t_err) or, for ERR_OK, the "problems" array of the result (warnings).
err_t cmdProblems( proto_req_t * t_req, const problems_t * t_problems, err_t t_err );

// ---------------------------------------------------------------- I2C helpers (cmd_i2c.c)

// "addr" as a number or "0x44" text, 0x08–0x77.
bool cmdArgAddr( proto_req_t * t_req, uint8_t * t_addr );

// Optional "mux_ch" 0–3 (needs a multiplexer in the running configuration); -1 when absent.
bool cmdArgMuxCh( proto_req_t * t_req, int * t_ch );

// Who owns an address: "system" (INA237, multiplexer) or the id of the running node that claims it on this channel
// (the main segment counts for every channel). False and "" when nobody.
bool cmdI2cOwner( int t_muxCh, uint8_t t_addr, char * t_out, size_t t_size );

// ERR_I2C with details {code: nack | bus | timeout, addr} for a failed transaction.
err_t cmdI2cError( proto_req_t * t_req, err_t t_err, uint8_t t_addr );

// ---------------------------------------------------------------- J40 helpers (cmd_j40.c)

// Raw transfers (i2c.xfer, spi.xfer, uart.xfer) that t_send bytes of their own: ERR_REFUSED (reported) while STOP or
// a protection fault is latched, since what no node owns may still be an actuator. Reads stay allowed, and so does
// everything during an unarmed preview (the bus tools serve editing).
err_t cmdRawMaySend( proto_req_t * t_req, bool t_sends );

// Optional "cs": "io10" | "io2" (0 | 1); t_default when absent.
bool cmdArgCs( proto_req_t * t_req, uint8_t t_default, uint8_t * t_cs );

// ERR_IN_USE (reported) when a running node owns what an SPI driver on chip select t_cs, or a UART driver, would use.
struct drv_model;
err_t cmdJ40Free( proto_req_t * t_req, const struct drv_model * t_m, uint8_t t_cs );
