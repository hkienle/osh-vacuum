// node.h – Node type interface (PLAN §4.4), parsed descriptors, the per-instance context and the helpers a node
// uses inside its tick (inNum, outNum, paramNum, …). Adding a native node type = one file in nodes/ + one line in
// nodes/node_list.def.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/err.h"
#include "base/value.h"
#include "caznic/limits.h"
#include "cJSON.h"

// Writes a JSON descriptor as plain tokens and turns it into a string literal, so descriptors next to the code
// need no escaping: CZ_JSON( { "name": "Map range", … } ). No comments and no '#' outside strings inside.
#define CZ_JSON( ... ) #__VA_ARGS__

typedef struct node_ctx     node_ctx_t;
typedef struct catalog_entry catalog_entry_t;

// ---------------------------------------------------------------- descriptors (parsed once by the catalog)

typedef enum { PT_NUM = 0, PT_BOOL, PT_ENUM, PT_COLOR, PT_TEXT, PT_NUM_LIST, PT_ADDR, PT_EXPR, PT_COUNT } param_type_t;

typedef struct {
  const char * id;                   // points into the descriptor JSON, stable while the catalog entry lives
  uint8_t      type;                 // val_type_t
  bool         pulse;                // bool true for exactly one tick (drawn differently, still a bool)
  bool         live;                 // input streamed by telemetry like an output (dashboard display blocks)
  int8_t       param;                // index of the parameter that holds the default when unconnected, -1 = none
  uint8_t      decimals;             // formatting when a num feeds a text input
  char         unit[12];             // internal text form ("\x7F" "C" for °C), "" when none
  value_t      def;                  // default when unconnected and no parameter is named
  char         defText[kTextMax + 1];  // storage of a text default
} port_desc_t;

typedef struct {
  const char *  id;
  uint8_t       type;     // param_type_t
  bool          rebuild;  // structural: a change recompiles the graph
  bool          live;     // drivers: a change runs `write` instead of `init`
  bool          hardware; // a fact of the vacuum (motor signal, LED count …): from the hardware profile (graph/layers.h)
  bool          hasMin;
  bool          hasMax;
  float         min;
  float         max;
  uint16_t      maxLen;   // text and expr
  const cJSON * json;     // the descriptor entry (default, options, labels, show_if, info)
  const cJSON * options;  // enum: [{v, label}], addr: ["0x44", …]; NULL otherwise
} param_desc_t;

typedef struct {
  const char *   name;
  const char *   category;
  port_desc_t *  inputs;
  uint8_t        inCount;
  port_desc_t *  outputs;
  uint8_t        outCount;
  param_desc_t * params;
  uint8_t        paramCount;
  const cJSON *  resources;  // array of templates such as "btn:{button}"
  bool           sideEffect; // category output or device: the node acts on hardware even without outgoing links
} node_desc_t;

// ---------------------------------------------------------------- parameter values

typedef struct {
  float    num;                 // num, bool (0/1), color (0xRRGGBB), enum numeric value or option index, addr value
  char *   str;                 // enum string value, text (internal form), expr, addr ("0x3D"); "" otherwise
  uint16_t strCap;              // capacity of str including the terminator (live updates must fit)
  uint8_t  listLen;             // num_list
  float    list[kNumListMax];
} param_val_t;

// ---------------------------------------------------------------- node interface

typedef struct {
  err_t ( *start )( node_ctx_t * t_n );  // initialise the device (io task); ERR_OK or a bus / check error
  err_t ( *poll )( node_ctx_t * t_n );   // read the device and publish outputs (io task)
  err_t ( *write )( node_ctx_t * t_n );  // inputs or live parameters changed (io task)
  void ( *stop )( node_ctx_t * t_n );    // node removed: leave the device in a safe state (io task)
  err_t ( *probe )( node_ctx_t * t_n );  // does the device still answer? (io task; address only, no data)
  // Code blocks (M23 contract §2.10): start, poll and write may return ERR_PENDING after posting VM work; the
  // scheduler then calls the same hook again on later steps until it returns its result. Meanwhile only safe and stop
  // run, and neither may block. ERR_TRAP and ERR_BUDGET mean the instance is dead: a new one is made at the next start.
  // Actuators (proposal §2.5): does the node move something? While safetyActuatorsHeld() the scheduler calls safe
  // once (send the bytes that hold it; errors are ignored, io task); then only poll runs, with t_n->ioHeld set, and
  // must fail with ERR_REFUSED instead of sending anything. No start, write or probe until the hold ends.
  bool ( *actuator )( const node_ctx_t * t_n );
  void ( *safe )( node_ctx_t * t_n );
} node_io_t;

typedef struct {
  const char *      type;        // "map_range"
  uint8_t           rev;         // bump when the state layout or the semantics change
  const char *      descriptor;  // JSON: name, category, summary, inputs, outputs, params, resources, hints
  uint16_t          stateSize;   // bytes of per-instance state (zeroed before init)
  err_t ( *init )( node_ctx_t * t_n );                       // claim services, reset state; may be NULL
  void ( *tick )( node_ctx_t * t_n );                        // read inputs, write outputs; must not block
  err_t ( *param )( node_ctx_t * t_n, const char * t_id );   // a parameter changed live; may be NULL
  void ( *deinit )( node_ctx_t * t_n );                      // release services; may be NULL
  void ( *post )( node_ctx_t * t_n );                        // after all nodes ticked; may be NULL. A type with
                                                             // `post` is a unit delay: ordered as a source, its
                                                             // inputs are latched here (PLAN §4.3, `previous`)
  const node_io_t * io;                                      // I/O hooks run by the io task; may be NULL
  // Native types for a Qwiic device describe it in a "driver" block of their descriptor, as driver files do (id,
  // version, kind, vendor, links, i2c.addr, i2c.current_ma), so the app, the rail budget and i2c.scan treat both
  // kinds alike. detect: does the device at t_addr (on multiplexer channel t_muxCh, -1 = main segment) identify as
  // this type? Reads only; called by i2c.scan (link task). NULL = cannot tell (an address match is all there is).
  bool ( *detect )( int t_muxCh, uint8_t t_addr );
  // The picture for the dashboard's display mirror: 0xRRGGBB row by row into t_px (at most t_max), the row width into
  // *t_width; returns the pixel count (0 = nothing to show). Link task, runtime lock held. NULL = no pixel mirror.
  uint16_t ( *mirror )( const node_ctx_t * t_n, uint32_t * t_px, uint16_t t_max, uint8_t * t_width );
} node_type_t;

// ---------------------------------------------------------------- instance

typedef enum { NODE_OK = 0, NODE_INIT, NODE_MISSING, NODE_ERROR, NODE_OVERRUN, NODE_DISARMED, NODE_STATE_COUNT } node_state_t;

typedef struct {
  char seq[12];   // driver sequence ("poll") or "node"
  char op[24];    // op path ("poll/4"), "" for native nodes
  char code[12];  // "nack", "bus", "timeout", "check", "range", "budget", "unsupported", …
  char msg[64];
} node_err_t;

typedef struct {
  const value_t *     src;       // source output slot, NULL when unconnected
  const port_desc_t * srcPort;   // formatting of the source (num → text)
  const param_val_t * defParam;  // unconnected input whose default is a parameter
  const value_t *     ovr;       // forced value (override.set), NULL otherwise
  value_t             conv;      // result of the last conversion
  char *              textBuf;   // kTextMax + 1 bytes for text inputs
} in_bind_t;

struct node_ctx {
  const catalog_entry_t * entry;
  const node_type_t *     type;
  const node_desc_t *     desc;
  const char *            id;
  const char *            cfgId;     // id of the configuration the node belongs to (values kept per configuration)
  uint16_t                index;     // position in the configuration
  value_t *               out;       // desc->outCount output slots
  char **                 outText;   // buffer per output (text outputs only, else NULL)
  in_bind_t *             in;        // desc->inCount input bindings
  param_val_t *           params;    // desc->paramCount values
  void *                  state;     // entry stateSize bytes
  uint32_t                tick;      // graph tick counter (10 ms steps)
  char **                 res;       // expanded resources (for graph.status)
  uint8_t                 resCount;
  // status (written by the node, the runtime or the io scheduler)
  volatile uint8_t        status;    // node_state_t
  bool                    hasErr;
  node_err_t              err;
  uint16_t                periodMs;  // achieved I/O period, 0 = not an I/O node
  // I/O scheduling (io task)
  uint32_t                ioEveryMs;     // poll period requested by the node in init, 0 = no polling
  uint32_t                ioWriteMinMs;  // minimum time between write runs
  volatile bool           ioWritePending;  // set by tick or param hooks: run the write hook (rate limited)
  volatile bool           ioRestart;       // set by a param hook: run the start hook again
  node_err_t              ioErr;           // filled by a failing I/O hook (sequence, op, code, message)
  uint8_t                 ioPhase;       // iosched_phase_t
  uint8_t                 ioFails;
  bool                    ioCheck;       // a bus error: polls and writes wait for the next probe
  bool                    ioReinit;      // the device was gone (unplugged?): start again once it answers
  bool                    ioHeld;        // an actuator held by safety: safe bytes sent, only reading polls run
  bool                    ioHeldQuiet;   // … and its poll would send: nothing runs until the hold ends
  uint8_t                 ioBusy;        // iosched_busy_t: the hook that returned ERR_PENDING and is called again
  uint8_t                 ioTraps;       // traps and exhausted budgets in a row (code blocks)
  bool                    ioOff;         // kIoMaxTraps reached: nothing runs until the next graph swap
  bool                    ioClaim;       // the node holds resources its stop hook releases, in any phase (code blocks)
  uint32_t                ioNextMs;
  uint32_t                ioProbeMs;     // next presence probe
  uint32_t                ioLastWriteMs;
  uint32_t                ioLastPollMs;
  bool                    carried;       // during a swap: state moved between this node and its counterpart in the
                                         // other graph (skips deinit of the old and init of the new node)
  bool                    failed;        // init failed: tick is skipped and the outputs stay invalid
  bool                    ovrOut;        // at least one output is overridden (override.set)
};

// ---------------------------------------------------------------- helpers used inside ticks

// Effective value of an input after override, link, conversion or default.
const value_t * nodeIn( node_ctx_t * t_n, uint8_t t_i );

float        inNum( node_ctx_t * t_n, uint8_t t_i );    // NaN when invalid
bool         inBool( node_ctx_t * t_n, uint8_t t_i );   // false when invalid
uint32_t     inColor( node_ctx_t * t_n, uint8_t t_i );  // 0 when invalid
const char * inText( node_ctx_t * t_n, uint8_t t_i );   // "--" when invalid
bool         inValid( node_ctx_t * t_n, uint8_t t_i );
bool         inConnected( const node_ctx_t * t_n, uint8_t t_i );  // linked (or overridden)

void outNum( node_ctx_t * t_n, uint8_t t_i, float t_v );  // NaN marks the output invalid
void outBool( node_ctx_t * t_n, uint8_t t_i, bool t_v );
void outColor( node_ctx_t * t_n, uint8_t t_i, uint32_t t_rgb );
void outText( node_ctx_t * t_n, uint8_t t_i, const char * t_s );  // copies (internal text form)
void outInvalid( node_ctx_t * t_n, uint8_t t_i );
void outValue( node_ctx_t * t_n, uint8_t t_i, const value_t * t_v );

// Parameter access by id (linear search over at most kMaxParamsPerNode entries).
int                 paramIndex( const node_desc_t * t_d, const char * t_id );
const param_val_t * paramGet( const node_ctx_t * t_n, const char * t_id );  // NULL if unknown
float               paramNum( const node_ctx_t * t_n, const char * t_id );  // NaN if unknown
bool                paramBool( const node_ctx_t * t_n, const char * t_id );
uint32_t            paramColor( const node_ctx_t * t_n, const char * t_id );
const char *        paramStr( const node_ctx_t * t_n, const char * t_id );  // "" if unknown
bool                paramIs( const node_ctx_t * t_n, const char * t_id, const char * t_value );  // string enum test

// Node time in milliseconds, from the tick counter (deterministic, PLAN §4.3).
uint32_t tickMs( const node_ctx_t * t_n );

// Sets the node state and error (t_err may be NULL); posts a `node` event when the state changes.
void nodeSetState( node_ctx_t * t_n, node_state_t t_state, const node_err_t * t_err );

// Convenience: state NODE_ERROR with code and message.
void nodeFail( node_ctx_t * t_n, const char * t_code, const char * t_msg );

// "ok" | "init" | "missing" | "error" | "overrun" | "disarmed".
const char * nodeStateName( node_state_t t_state );

// True if t_id matches [a-z][a-z0-9_]{0,15} (node, port and parameter ids).
bool nodeIdValid( const char * t_id );
