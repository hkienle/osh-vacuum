// drv_model.h – In-memory form of a loaded driver (PLAN §5.4): its bus (I2C, SPI or UART on J40), number slots,
// buffers, flattened op arrays, byte templates and compiled expressions. Built by drv_load, immutable afterwards, read
// by drv_exec, drv_node and drv_display. A code package (M23 contract §2.6) uses the same model without sequences:
// its ports, parameters, bus, safe bytes and the `code` block; drv_code runs it.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "base/value.h"
#include "cJSON.h"

enum {
  kDrvIdMax       = 24,     // characters of a driver id
  kDrvMaxOps      = 512,    // ops of all sequences together
  kDrvMaxBufs     = 8,      // read buffers
  kDrvMaxBufBytes = 256,    // bytes of all buffers together
  kDrvMaxRead     = 64,     // bytes one I2C or SPI transaction reads (UART: kUartRxMax)
  kDrvMaxPorts    = 24,     // inputs + outputs
  kDrvMaxParams   = 16,     // driver parameters (addr, mux_ch and text_size are added on top)
  kDrvMaxVars     = 16,
  kDrvMaxLocals   = 16,
  kDrvMaxDepth    = 4,      // nested if / until / repeat / call levels below a sequence
  kDrvMaxRunOps   = 2000,   // op executions per run (runtime guard, error `budget`)
  kDrvMaxRepeat   = 64,
  kDrvMaxNamed    = 16,     // named sequences (`seq`)
  kDrvMaxAddrs    = 16,     // selectable addresses (NeoSlider: 0x30–0x3F)
  kDrvMaxAux      = 4,      // further fixed addresses
  kDrvMaxSafe     = 4,      // safe-byte transactions of an actuator
  kDrvMinPollMs   = 10,
  kDrvCaps        = 2,      // capability level of this interpreter (`hello.drv_caps`, `requires`); 2: actuators
  kDrvCapsActuator = 2,      // level an `actuator` file must require, so a firmware without the hold refuses it
  kDrvNone        = 0xFFFF, // "no template / expression / block"
};

// Sequences: the fixed ones, then the named ones (`seq`) from DRV_SEQ_NAMED on.
typedef enum {
  DRV_SEQ_DETECT = 0,
  DRV_SEQ_INIT,
  DRV_SEQ_POLL,
  DRV_SEQ_WRITE,
  DRV_SEQ_DEINIT,
  DRV_SEQ_FLUSH,  // display profile
  DRV_SEQ_NAMED
} drv_seq_id_t;

typedef enum { DRV_BUS_I2C = 0, DRV_BUS_SPI, DRV_BUS_UART, DRV_BUS_NONE } drv_bus_kind_t;  // NONE: code logic

// How a code package runs: in the VM from /drv/<id>.wasm, or compiled into the image (bundled, reviewed packages).
typedef enum { DRV_CODE_NONE = 0, DRV_CODE_WASM, DRV_CODE_NATIVE } drv_backend_t;

typedef enum { DRV_LAYOUT_PAGES = 0, DRV_LAYOUT_RGB565 } drv_layout_t;

typedef enum {
  DRV_OP_XFER = 0,  // I2C, SPI: write, read or write-read ({ "w": …, "r": n, "to": buf, "at": aux, "dc": 0 })
  DRV_OP_WRITES,    // I2C, SPI: several write transactions
  DRV_OP_WAIT,
  DRV_OP_SET,
  DRV_OP_CHECK,
  DRV_OP_IF,
  DRV_OP_UNTIL,
  DRV_OP_REPEAT,
  DRV_OP_CALL,
  DRV_OP_FB,        // whole framebuffer in chunks
  DRV_OP_FB_PAGES,  // per page: command, then the page in chunks
  DRV_OP_X,         // SPI: full duplex ({ "x": …, "to": buf }), the bytes clocked in while the template goes out
  DRV_OP_TX,        // UART: send a template
  DRV_OP_RX,        // UART: receive n bytes, or up to an end byte ({ "rx": n } / { "rx_until": "0A", "max": n })
  DRV_OP_RX_FLUSH,  // UART: drop what was received and not read
  DRV_OP_KIND_COUNT
} drv_op_kind_t;

typedef struct {
  uint16_t first;  // index into drv_model_t.ops
  uint16_t count;
} drv_block_t;

typedef struct {
  uint8_t     kind;     // drv_op_kind_t
  uint8_t     at;       // bus ops: 0 = the node's address, k = aux address k - 1
  uint8_t     buf;      // XFER with a read, X, RX: target buffer
  uint8_t     rlen;     // XFER: bytes to read, 0 = write only; X: bytes of the template; RX: most bytes
  int8_t      dc;       // SPI ops: level of the D/C line, -1 = the driver has none
  int16_t     until;    // RX: end byte, -1 = exactly rlen bytes
  uint8_t     slot;     // REPEAT: counter local; FB_PAGES: the `page` local
  uint16_t    tpl;      // XFER: write template (kDrvNone = read only); WRITES: first template; FB_PAGES: command
  uint16_t    tpl2;     // FB, FB_PAGES: chunk prefix template
  uint16_t    n;        // WRITES: templates; SET: assignments; REPEAT: count; FB, FB_PAGES: chunk bytes (0 = all)
  uint16_t    expr;     // CHECK, IF, UNTIL: condition; SET: first assignment
  uint16_t    msg;      // CHECK: offset of the message in strings (kDrvNone = generic)
  uint16_t    path;     // offset of the op path ("poll/4", "init/5/then/0") in strings
  uint32_t    us;       // WAIT: duration; UNTIL, RX: timeout
  uint32_t    everyUs;  // UNTIL: interval between tries
  drv_block_t a;        // IF: then; UNTIL, REPEAT: do; CALL: the called sequence
  drv_block_t b;        // IF: else
} drv_op_t;

typedef enum { DRV_SEG_BYTE = 0, DRV_SEG_EXPR, DRV_SEG_CRC_MODBUS } drv_seg_kind_t;  // = hex_seg_kind_t

typedef struct {
  uint8_t  kind;  // drv_seg_kind_t
  uint8_t  byte;  // DRV_SEG_BYTE
  uint8_t  enc;   // DRV_SEG_EXPR: hex_enc_t
  uint16_t expr;
} drv_seg_t;

typedef struct {
  uint16_t first;  // index into segs
  uint8_t  count;
  uint8_t  bytes;  // bytes the template produces (≤ 64)
} drv_tpl_t;

typedef struct {
  uint32_t off;  // into code
  uint16_t len;
} drv_expr_t;

typedef struct {
  uint8_t  slot;  // number slot that receives the value
  uint16_t expr;
} drv_set_t;

typedef struct {
  char     id[17];
  uint8_t  type;     // val_type_t (code packages: text outputs too)
  double   def;      // inputs: initial value (num, bool 0/1, color 0xRRGGBB)
  bool     hasSafe;  // inputs: value used while the input is invalid (else the last value)
  double   safe;
} drv_port_t;

typedef struct {
  char    name[17];
  uint8_t offset;  // offset in the buffer area (the total is at most 256)
  uint8_t size;
} drv_buf_t;

// Display profile (§5.3.2). Standard display inputs line1…line4 (text), bar (num), on (bool) come first.
typedef struct {
  uint16_t width;
  uint16_t height;
  uint8_t  maxFps;
  uint8_t  layout;  // drv_layout_t: how fb sends the (always monochrome) framebuffer
  uint16_t fg565;   // rgb565: colours of set and clear pixels
  uint16_t bg565;
} drv_display_t;

// SPI device on J40.
typedef struct {
  uint32_t hz;
  uint8_t  mode;
  uint8_t  cs;  // default chip select: 0 = IO10, 1 = IO2
  bool     dc;  // IO2 is the D/C line (the chip select is then IO10)
} drv_spi_t;

// The J40 UART.
typedef struct {
  uint32_t baud;
  uint8_t  dataBits;
  char     parity;  // 'N', 'E', 'O'
  uint8_t  stopBits;
  bool     rs485;   // IO2 switches the transceiver's direction
} drv_uart_t;

typedef struct drv_model {
  char          id[kDrvIdMax + 1];
  char          version[24];
  char          name[25];
  char          kind[12];        // sensor | input | display | light | io | actuator
  uint8_t       bus;             // drv_bus_kind_t
  drv_spi_t     spi;
  drv_uart_t    uart;
  uint8_t       addrs[kDrvMaxAddrs];
  uint8_t       addrCount;
  uint8_t       aux[kDrvMaxAux];
  uint8_t       auxCount;
  uint32_t      speedHz;         // i2c.speed: the clock the durations are checked at (0 on SPI and UART)
  uint32_t      minBusHz;        // slowest I2C clock at which every fixed sequence still fits its budget (0 likewise)
  // symbols: number slots are [params][inputs][outputs][vars][locals]
  uint8_t       paramCount;      // driver parameters; their values are the node's first parameters
  bool          paramLive[kDrvMaxParams];
  uint8_t       inCount, outCount, varCount, localCount;
  uint8_t       inBase, outBase, varBase, localBase, slotCount;
  drv_port_t    inputs[kDrvMaxPorts];
  drv_port_t    outputs[kDrvMaxPorts];
  double        varInit[kDrvMaxVars];
  drv_buf_t     bufs[kDrvMaxBufs];
  uint8_t       bufCount;
  uint16_t      bufBytes;
  // code
  drv_op_t *    ops;
  uint16_t      opCount;
  drv_tpl_t *   tpls;
  uint16_t      tplCount;        // templates and expressions: the executor refuses an index past these
  uint16_t      exprCount;
  drv_seg_t *   segs;
  drv_set_t *   sets;
  drv_expr_t *  exprs;
  uint8_t *     code;
  char *        strings;
  drv_block_t   seqs[DRV_SEQ_NAMED + kDrvMaxNamed];
  bool          hasSeq[DRV_SEQ_NAMED + kDrvMaxNamed];
  uint8_t       namedCount;
  uint16_t      namedNames[kDrvMaxNamed];  // string offsets of the named sequences' names
  uint32_t      pollEveryMs;     // 0 = no poll
  uint32_t      writeMinMs;
  uint32_t      worstMs[DRV_SEQ_NAMED];  // static worst-case duration per fixed sequence
  bool          isDisplay;
  drv_display_t display;
  // actuators (proposal §2.5): what they move and the bytes the host sends to hold them, built from parameters only
  bool          actuator;
  uint16_t      moves;           // string offset ("the relays")
  uint8_t       safeCount;
  uint16_t      safeTpl[kDrvMaxSafe];
  uint16_t      safePath[kDrvMaxSafe];  // string offsets ("actuator/safe/0")
  bool          commands;        // sends bytes to a device on J40: it can command whatever is attached
  // code packages (M23): set when the file has a "code" block
  bool          isCode;
  bool          codeNative;      // code.native: a bundled copy may run compiled into the image
  uint8_t       backend;         // drv_backend_t; DRV_CODE_NONE until drv_registry chose one
  char          sha256[65];      // code.wasm_sha256 (lower-case hex)
  uint32_t      wasmBytes;       // size of the module (0 when native)
  uint32_t      periodMs;        // period_ms: drv_poll runs this often
  uint8_t       paramType[kDrvMaxParams];  // param_type_t of the package's own parameters
  uint8_t       paramTextMax[kDrvMaxParams];  // text parameters: max_len
  // node integration
  cJSON *       descriptor;      // generated node type descriptor; handed to the catalog by drv_registry
  cJSON *       tests;           // the `tests` array when loaded with tests, else NULL
  uint16_t      stateSize;       // bytes of per-node state (drv_node)
} drv_model_t;

// Text of a string offset.
static inline const char * drvStr( const drv_model_t * t_m, uint16_t t_off ) { return t_m->strings + t_off; }
