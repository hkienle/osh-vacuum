# Proposal: custom blocks, SPI and UART, display screens, logic blocks, settings, editor handling

**Status:** v2 approved 2026-12-04; built milestone by milestone (§6). Done: M17 set values and settings, M18 screens
and the device menu, M19 logic blocks and search words, M20 the node editor (§9), M21 SPI and UART on J40, M22
actuators (safe bytes, the hold, the arm and install dialogs; a PCA9685 servo board and a Modbus relay board), M23 the
custom-block runtime (WAMR with metering, packages, native back end, SDK and in-app compiler), M24 the custom-block
examples (`pid`, and `bno085` and `icm20948_fusion` bundled into the firmware), M25 the review pass (as M16, in both
designs, in Simple and Expert). Every milestone of this proposal is done.

**What v2 changes:**
- It folds in Fable's review of v1: blockers B1–B3, important I1–I7, and the proposed cuts.
- It adds five topics the owner asked for:
  - ready-made display screens, chosen in the display node;
  - the logic blocks that are still missing;
  - a settings concept;
  - a complete specification of how the node editor is handled;
  - UART for sensors and actuators.

**What it extends:** PLAN.md §3 (hardware), §4 (graph), §5 (drivers), §7 (app), §8 (MCP) and §9 (UI).

**Decisions:** §10 lists what the owner is asked to decide.

## 0. In short

1. **Custom blocks (C code).** What is too complex for a UI is written by an AI over MCP, in C, and appears in the graph
   as a **custom block**.
   - With a bus it is a driver, e.g. a BNO085 with sensor fusion. Without a bus it is logic with a fixed period, e.g.
     a PID controller or a state machine.
   - It runs on the device in a WebAssembly sandbox with instruction metering.
   - The UI places it, wires it and sets it like any other node; authoring is MCP-only.
2. **SPI and UART on J40, for sensors and actuators.** The J40 UART is its own UART unit on its own pins, so it never
   collides with a UART motor.
   - Actuators (servo, pump, relay, motor controller) get host-enforced safety: the host blocks all transmission, and
     a fixed "safe" byte sequence is sent without the sandbox.
3. **Display screens.** Every display has ready-made screens: a big number, two values, a bar, a bar with a number,
   and more.
   - You pick them in the display node, and the node's inputs follow the screen.
   - Up to four screens per display can be switched from the graph.
   - Holding PLUS + MINUS for 2 s opens a menu on the display, built from the configuration's settings.
4. **Logic blocks.** The existing set already covers toggle, if/else, compare, AND/OR, delays and counters.
   - Added: *If / else if*, *Choose by number*, *In range*, *Timer*, *Remember* (kept over power-off), *Sequence*,
     *PID* (Expert), and dashboard controls (a switch, a slider or a button on the dashboard).
5. **Settings.** The Settings tab is reorganised by what the person wants to do:
   - *Use* (values while using, saved at once);
   - *My vacuum* (the hardware that is built in);
   - *Safety*, *Device* and *App*.

   A value changed in Settings, on the dashboard or in the device menu is kept on the device as a "set value" over the
   configuration's default, and never rewrites the configuration.
6. **Node editor.** A complete interaction specification (§9): wires, ports, one or many connections, deleting, touch,
   keyboard. It comes with the gaps found in the current editor and their fixes.

---

## 1. Custom blocks

### 1.0 Principle: written over MCP, used in the UI

| | UI (Simple and Expert) | MCP only |
|---|---|---|
| Use | Place from the palette, wire, set parameters, live values, status and errors | the same |
| Inspect | Description, ports, parameters; Expert: the source read-only, size, limit use, version | `drivers_get` |
| Author | — | `drivers_build`, `drivers_validate`, `drivers_test`, `drivers_install`, `drivers_remove` |
| Share | Export or import a file; the import dialog states what the block can do (§2.5) | `drivers_get` returns the bundle |

**One toolset and one node-type family** (review, minor): code blocks are driver packages.
- Their node type is `drv:<id>`, and the existing `drivers_*` tools gain `drivers_build`.
- A package with a bus is a **code driver**. It is listed under its device category with a small "custom" mark.
- A package with `"bus": "none"` is **code logic**, listed in the palette category **Custom blocks**.
- Auto-install, precedence, removal and limits stay the paths of PLAN §5.7.

**The descriptor is written by the AI** (names, units, ranges, info texts, Simple/Expert per parameter).
- Validation checks that the names and info texts are present. Whether they are plain words it cannot check;
  `drivers_guide` states the rules.

### 1.1 Decision: C → WebAssembly on WAMR, plus a native back end for bundled drivers

| Option | Isolation | Firmware build needed | In the simulator | Verdict |
|---|---|---|---|---|
| Native C in the firmware (today `is31fl3741.c`) | none | yes | yes | Back end for **bundled, reviewed** code drivers (same source, §1.3) |
| ELF loader (`espressif/elf_loader`) | none | no | no | rejected |
| Lua, Berry, MicroPython | good | no | yes | rejected: vendor libraries are C |
| **C → wasm32, WAMR fast interpreter** | sandbox with instruction metering | no | yes | **for installed blocks** |

**Same source, two back ends** (review, alternative 1):
- Each code driver is written against `caznic_driver.h`.
- Bundled drivers that we review are compiled natively into the firmware, which removes the interpreter's speed risk
  for them.
- Installed blocks, from an AI or a file, always run in WAMR.
- A test runs both back ends against the same test vectors.

PLAN §5.1's arguments against WebAssembly modules still hold for the declarative format, which stays the default.

### 1.2 Package

```
drivers/bno085/
  driver.json   manifest: id, version, name, bus (i2c | spi | uart | none), ports, params, resources, period_ms,
                dashboard hints, actuator + safe bytes (§2.5), tests; "code" instead of detect/init/poll/write ops
  src/*.c *.h   sources; vendor code keeps its licence file
  bno085.wasm   build output, reproducible (CI rebuilds and compares bytes)
```

**Transfer** (I4). This replaces the 64 kB upload limit of PROTOCOL §xfer for packages.
- Binary `xfer` chunks, with caps of 16 kB for the manifest and 192 kB for the wasm.
- A content hash: the device answers "already have it" and the upload is skipped, so repeated `drivers_test` runs
  over Bluetooth stay fast.

**Device files:** `/drv/<id>.json` and `/drv/<id>.wasm`.

**Limits:**
- at most 4 code packages loaded, and at most 6 instances of code blocks;
- these count against the 8 driver nodes;
- linear memory ≤ 128 kB per instance, in PSRAM.

### 1.3 Driver API (`caznic_driver.h`)

The driver exports these functions. The host calls each one, and never two of one instance at a time.

```c
int  drv_detect(void);   // optional (I2C ID check); not run by i2c_scan for code drivers (cost, review minor)
int  drv_init(void);
int  drv_poll(void);     // code drivers: every poll_ms; code logic: every period_ms (§1.5)
int  drv_write(void);    // inputs or live parameters changed
void drv_stop(void);
int  drv_safe(void);     // optional extra for actuators; the host's own safe bytes come first (§2.5)
```

The host provides these imports. Each one is checked.

```c
// Bus: only the node's own device or chip select or UART, plus declared aux addresses.
// Max 256 bytes per transfer; the HAL timeout grows with the length (I2).
int  cz_i2c_write(const uint8_t *d, size_t n);           int cz_i2c_read(uint8_t *d, size_t n);
int  cz_i2c_write_read(const uint8_t *w, size_t wn, uint8_t *r, size_t rn);
int  cz_i2c_aux(uint8_t addr, const uint8_t *w, size_t wn, uint8_t *r, size_t rn);
int  cz_spi_transfer(const uint8_t *tx, uint8_t *rx, size_t n, uint32_t flags);  // keep CS
int  cz_uart_write(const uint8_t *d, size_t n);   // refused while an actuator is unsafe (§2.5)
int  cz_uart_read(uint8_t *d, size_t max, uint32_t timeout_ms);   int cz_uart_available(void);

// Ports and parameters, by the indices of a header generated from the manifest.
// The types are num, bool, color (0xRRGGBB) and text.
float cz_in(int p);  bool cz_in_bool(int p);  uint32_t cz_in_color(int p);  bool cz_in_valid(int p);
void  cz_out(int p, float v);  void cz_out_bool(int p, bool b);  void cz_out_color(int p, uint32_t c);
void  cz_out_text(int p, const char *s);  void cz_out_invalid(int p);
float cz_param(int i);  int cz_param_text(int i, char *buf, size_t n);

// Time and the rest.
uint64_t cz_micros(void);  uint32_t cz_millis(void);  void cz_delay_us(uint32_t us);  // ≤ 20 ms per call
bool     cz_armed(void);                                 // actuators (§2.5)
void     cz_log(const char *msg);                        // rate-limited
int      cz_store_get(const char *k, void *b, size_t n);  int cz_store_set(const char *k, const void *b, size_t n); // ≤ 1 kB
```

- **SDK.** Freestanding, with `memcpy`, `memset` and `memmove`, compiler-rt builtins for 64-bit operations, a float
  `math.h` from musl (MIT) and `cz_fmt`. There is no malloc beyond `cz_alloc` from a fixed arena.
- **No displays in code blocks** (I2). Displays stay declarative: the display profile, including `rgb565` over SPI
  (§2.3).
- **Positions.** GPS latitude and longitude do not fit a float32 port (review, minor). Code drivers output them as
  degrees and a separate micro-degree remainder, or as text.

### 1.4 On the device

**Runtime**
- WAMR from the ESP-IDF component `espressif/wasm-micro-runtime`.
- Fast interpreter **with instruction metering** (`WASM_ENABLE_INSTRUCTION_METERING`,
  `wasm_runtime_set_instruction_count_limit`).
- No threads, no AOT, no WASI.

**Budgets: instructions plus host-call time** (B1). The time spent waiting for a bus mutex does not count (review: an
SSD1306 flush holds the bus for about 25 ms).

| Call | Instructions | Host-call time (excluding mutex waits) |
|---|---|---|
| `drv_init` | 20 M | 2000 ms |
| `drv_poll`, `drv_write` | 2 M | 150 ms, as declarative polls (I2) |
| `drv_stop` | 0.5 M | 100 ms |

- **When a budget runs out:** the instance traps → node `error`, naming the function → retry after 5 s → after three
  in a row it stays off until the configuration reloads.
- **A `for(;;){}` loop ends** through the meter, which works without the thread manager. This fixes B1:
  `wasm_runtime_terminate` alone cannot stop it.

**Task: `drvvm`** (I3)
- It runs at the io priority, with a 24 kB stack.
- `iosched` remains the only scheduler. For a code block it posts a job (`start`, `poll`, `write`, `stop`) to `drvvm`'s
  queue instead of calling it, and it receives the completion with the error state.
- The probe and restart logic (`m_busGen`, `m_restartAll`) stays in `iosched`, so a code block is "missing", "error"
  or "running" exactly like a declarative driver.

**Isolation.** A code block cannot:
- touch memory outside its own linear memory;
- call anything but the imports;
- reach another device, chip select or UART;
- run without a limit;
- influence anything except its output ports and its own bus device.

On J40, its "own bus device" can be an actuator; §2.5 says what follows from that.

### 1.5 Code logic: defined timing (B3)

- **Period.** Code logic runs every `period_ms`, which is at least 10 ms; the manifest sets it, and the parameter
  shows it.
- **One period late.** In one period it reads its inputs as the graph left them at the end of the last control tick,
  and its outputs reach the graph at the next tick. The editor shows this on the node: "updates every 20 ms, one step
  behind".
- **What it is for:** PID controllers, state machines, cleaning programs, filters.
- **What it is not for: fusion over another driver's outputs**, which would resample three unsynchronised rates. So
  fusion lives **inside the code driver** that reads the sensor.
  - Example: `icm20948_fusion` is a code driver that reads the ICM-20948 itself.
  - It is used instead of the declarative `icm20948` driver: both claim the same address, which the resource check
    keeps apart.

### 1.6 Building

- **Compiler.** `@yowasp/clang` (clang and lld as WebAssembly; about 104 MB unpacked, review I5) runs in the
  **desktop app**, which is the only place with MCP. It is loaded the first time something is built, then cached.
- **Command line.** `caznic-tool driver build | test | check` runs the same package under Node, for CI and for Claude
  Code with a shell. It is needed from M23 on.
- **No wasi-sdk download fallback.** It would mean downloading unsigned native binaries (I5).
- **Spike at the start of M23:** compile time and memory in WKWebView (macOS) and WebView2 (Windows). A failure moves building
  into the Node side of `caznic-tool`, which the desktop app spawns.

### 1.7 Simulator and tests

- **WAMR in the Emscripten simulator** (spike in M23). The fallback is the browser's WebAssembly engine, with the same
  C host API and fuel counted by an instrumentation pass at build time.
- **Test vectors** work as for declarative drivers and run in `drivers_validate`, in CI and in the simulator as a fake
  device.
- **Code logic tests** are input/output sequences: `{"inputs": …, "after_ms": …, "expect": …}`.

### 1.8 AI flow over MCP

1. `drivers_guide {section: "code"}`.
2. Probe with `i2c_scan` / `i2c_transfer`, and the new `spi_transfer` / `uart_transfer`.
3. `drivers_build`.
4. `drivers_validate`.
5. `drivers_test`: the device runs it from RAM; returns the trace, the outputs, and the instructions and time used
   against the budgets. For actuators it also runs a STOP and checks that the safe bytes went out (§2.5).
6. `drivers_install`.
7. `graph_add_node`.

### 1.9 First code blocks

- `icm20948_fusion`: a code driver; Madgwick over gyroscope, accelerometer and magnetometer. It can be checked on the
  owner's part.
- `bno085`: a code driver using CEVA SH-2 (Apache-2.0), over I2C only.
  - SH-2 keeps global state, so there is one instance.
  - It needs clock stretching, to be checked on hardware.
  - The SPI variant is not a fallback: it needs the INT and RST pins (I2).
- `pid`: code logic, as the reference example for logic.

---

## 2. SPI and UART on J40, sensors and actuators

### 2.1 Hardware facts

**J40** is a 2×7 header at 2.54 mm and is **not populated**: a header has to be soldered on. Its pins:
- 5V_EXT, 3V3_EXT and GND;
- SPI: CS on IO10, SCK on IO12, MOSI on IO11, MISO on IO13;
- I2C: SCL and SDA;
- TXD0 and RXD0 on pins 11 and 12;
- IO2.

It is unprotected 3.3 V logic.

**UART.** The ESP32-S3 has UART0 (the console), UART1 (free) and UART2 (the motor on J61, `hal_motor.c:13`).
- **J40 modules use UART1, routed to the TXD0/RXD0 pads** (I1). Re-routing disconnects the console and the panic
  output cleanly, which taking over UART0 would not.
- The bootloader log is set to none.
- The ROM still prints at every reset, and a wake from deep sleep is a reset. Suppressing that permanently would need
  a one-time eFuse, which the owner decides (D2).
- The app's log level stays as it is, so its startup log reaches the pads at every boot and wake too, and so does
  every log line while no node holds the J40 UART. A module only stops seeing the console once the UART is open; a
  reconfiguration keeps the pads.
- **A UART module on J40 never collides with a UART motor.**
- **The confirmation this needs is about the debug console**, not the motor. The first time a configuration uses the
  J40 UART: "The J40 UART is used by this module. The debug log moves to the app (Device → Log)." Actuators get a
  further warning about the boot text (§2.5).

**Power.** 3V3_EXT is off at boot, so modules powered from it miss the boot text. A module with its own supply sees it.

**Half-duplex and RS-485.** IO2 can be the direction pin (the ESP32's RS-485 mode).
- IO2 floats at reset and in sleep, so the adapter needs a **pull-down on DE**. The guide says this.
- Typical serial-bus servos are single-wire TTL at 5–7 V, not RS-485, so they need a level-shifting adapter.

### 2.2 Resources

| Resource | Claimed by |
|---|---|
| `spi:j40` | the SPI bus (shared) |
| `spi:cs:io10`, `spi:cs:io2` | one chip select each |
| `pin:io2` | a chip select, D/C, or the RS-485 direction pin; exclusive |
| `uart:j40` | the J40 UART |
| `uart:j61` | the motor (UART protocols) |
| `j61:sig` | the motor (always) |

An SPI display needs D/C, so it takes IO2 and is then the only SPI device.

### 2.3 Declarative format: `spi` and `uart`

```jsonc
"spi":  { "hz": 8000000, "mode": 0, "cs": "io10", "dc": "io2" },
// ops:  { "x": "9F 00 00 00", "to": "id" } · { "w": "2A 00 00 00 EF", "dc": 0 }
"uart": { "baud": 9600, "format": "8N1", "port": "j40", "rs485": false },
// ops:  { "tx": "FF 01 86 00 00 00 00 00 79" } · { "rx": 9, "to": "resp", "timeout_ms": 150 }
//       { "rx_until": "0A", "max": 82, "to": "line", "timeout_ms": 1000 } · { "rx_flush": true }
```

- **Test vectors** gain `x`, `tx` and `rx` lines.
- **Request/response devices** fit the declarative format, e.g. an MH-Z19 CO₂ sensor or a Modbus RTU relay board.
- **Streaming protocols** fit code drivers, e.g. NMEA GPS or continuous LiDAR frames.
- **Display profile:** `"layout": "rgb565"`, `"bus": "spi"` and `dc`, with the framebuffer in PSRAM.

### 2.4 Firmware and simulator

- **`port_esp32`:**
  - `hal_spi.c`: SPI2 with DMA;
  - `hal_uart.c`: UART1 on the J40 pads, with an RX ring buffer, the console hand-over and RS-485.
- **Core:** `spibus.c` and `uartport.c` own and lock their bus, like `i2cbus`.
- **Simulator:** fake SPI and UART devices from test vectors.
- **MCP:** raw `spi_transfer` and `uart_transfer` (Expert, own pins only).

### 2.5 Actuators on any bus (B2)

Actuators are servos, pumps, relays, a VESC or another motor controller, and sound modules.

**Declaration.**
- `"actuator": true`, with `moves` ("the lid servo") and **`safe`: a fixed byte sequence the host itself sends**
  (`tx` for UART, `w` for I2C, `x` for SPI). No sandbox or VM is involved, and it is sent within one io cycle: ≤ 20 ms
  after the cause.
- `drv_safe()` in code is an optional extra, called after the bytes.
- **Validation refuses an actuator without `safe` bytes**, and without a test vector proving them.

**When it applies.** The causes are:
- the preview is not armed;
- STOP is latched;
- a protection fault;
- the app link is lost during a preview;
- sleep;
- the block traps or overruns.

The host then sends the safe bytes, **blocks every further transmission** from the block (`cz_uart_write` and every
bus write fail; I2C and SPI reads stay allowed), and keeps it blocked until the cause is gone. Sensor values from
read-only operations stay live.

**Self-declaration is not trusted.** Every block that writes to a UART or SPI device on J40, or to an I2C address of an
unknown kind, counts as "**can command the attached device**":
- the import dialog and the arm dialog say so;
- they name the device;
- they do not say "sandboxed" in that case.

**What is promised, plainly:**
- The host guarantees that no bytes leave after the cause, and that the safe bytes go out.
- It cannot guarantee that the device stops: a bus servo holds its last position. That is the safe bytes' job, and the
  author's.
- This is best effort at io priority. It is not the hard cut of the motor and brush rails (PLAN §3.8).
- The INA237 current limits do not see actuators with their own supply.

The guide and the arm dialog say this.

**The arm switch** names everything it lets move: "Arming lets the motor, the brush and the lid servo move."

---

## 3. Display screens

### 3.1 Ready-made screens in the display node (owner's request; review alternative 2)

- **One choice: Screen.** Every display node gets a parameter **Screen** listing the ready-made screens for that
  display.
- **The inputs follow the screen.** The node's inputs are the slots of the chosen screen, named for what they show,
  e.g. "Number", "Label", "Bar".
- **Firmware support.** Ports gain `show_if`, as parameters already have. The firmware's descriptor checker and the
  app both learn it.
- **Existing configurations keep working:** the old inputs line1–4 and bar are the screen "Four lines".

| Screen | Slots (inputs) | 128×32 | 128×64 | 128×128 |
|---|---|---|---|---|
| **Big number** | Number, Unit, Label | ✓ | ✓ | ✓ |
| **Number + bar** | Number, Unit, Bar (0–100 %) | ✓ | ✓ | ✓ |
| **Bar** | Bar, Label | ✓ | ✓ | ✓ |
| **Two numbers** | Number 1, Label 1, Number 2, Label 2 (side by side) | ✓ | ✓ | ✓ |
| **Big + two small** | Big number, Unit, small 1, small 2 (with labels) | — | ✓ | ✓ |
| **Three rows** | Three label–value rows | — | ✓ | ✓ |
| **Four tiles** | 2 × 2 values with labels | — | — | ✓ |
| **Gauge** | Number, Minimum, Maximum, Label (half-circle) | — | ✓ | ✓ |
| **Trend** | Number, Label: the last 30 s as a line | — | ✓ | ✓ |
| **Icon + text** | Icon (battery, temperature, warning, fan, light, check, lock), Text | ✓ | ✓ | ✓ |
| **Battery** | Percent, Charging/low: a big battery symbol | ✓ | ✓ | ✓ |
| **Four lines** | Lines 1–4, Bar: today's panel | ✓ (2 lines) | ✓ | ✓ |

**How the screens are built**
- Numbers take the decimals and the unit of the port wired to them, automatically, so a "Format text" node is not
  needed. An Expert parameter overrides it.
- **Fonts:** 5×7 at 1×, 2× and 3×, plus a 10×16 and a 16×24 digit font for big numbers.
- **The RGB matrix (13×9)** keeps its modes (bar, colour, text) and gains two: **Number** (up to 3 digits) and
  **Icon**.

### 3.2 Several screens, switched from the graph

- **Up to four screens.** *Add screen* in the inspector gives the node Screens 1–4, each with its own type. The slots
  are grouped per screen on the node ("1 · Number").
- **Choosing the shown screen.** An input **Show screen** (1–4) chooses which is shown, so the graph decides. For
  example:
  - *Levels* or *Counter* on a button pages through the screens;
  - *If / else if* shows "Too hot" while the temperature is high.
- **Without the input** the node shows Screen 1.

### 3.3 The device menu

- **Opening and closing.** Hold PLUS + MINUS for 2 s: a menu opens on the display chosen in the configuration (the
  first display by default), if that display works; otherwise on the first display that works. Without one the chord
  does not open the menu and the buttons stay with the graph; a display that stops working closes it. The same chord
  closes it, as does 20 s without a press.
- **Contents.** The menu is built automatically from the configuration's **settings** (§5) that are num, bool or enum
  (I7; lists such as speed levels come later), in the Settings order and with the same names, units and ranges.
  Below them are "Bluetooth visible" (only in Bluetooth's "button" mode: it makes the device visible for 2 minutes,
  because the chord that would do that opens the menu when there is a display), "Info" (battery, temperature,
  firmware) and "Close".
- **Navigation is fixed** (simple to learn, one rule everywhere):
  - PLUS / MINUS move the cursor;
  - TRIG click edits the value and confirms it;
  - while editing, PLUS / MINUS change the value;
  - long MINUS goes back.
- **Values are kept as set values** on the device (§5.2), the same as from the Settings tab.

**Chords and the buttons** (I6)
- **Recognising the chord.** It is recognised when PLUS and MINUS are both down for 2 s. Single presses are not
  delayed.
- **Configurations with a device menu** step speeds on `click` (on release). `in_button.c` already suppresses `click`
  after a long press. While PLUS and MINUS are held for the menu they fire no `long`, and the press the menu takes
  over ends without `click`, `long` or `released`.
  - Validation warns when `pressed` or `down` of PLUS or MINUS is wired while the device menu is on.
  - The default configuration moves to `click`.
- **All three buttons for 1 s is still STOP** (PLAN §3.8d), and it wins over the chord.
- **While the menu is open,** PLUS, MINUS and TRIG belong to the menu, and the graph's Button nodes see them released.
- **Motor and actuators do not start while the menu is open.** The display shows "Menu open – motor off", so nothing
  is silently blocked. The menu does not open while the motor runs.

### 3.4 Later (not v1)

A storyboard Screens view with free navigation, Show-screen / Menu-action / Screen-state nodes, custom gestures, and
free pixel layouts. A free pixel layout could also be a custom block.

### 3.5 Rendering and mirror

- **One C renderer in the core** for mono (pages) and RGB565.
- **The dashboard mirror and the inspector preview** run the same renderer in the app's WASM core.
- **The device sends only the UI state** (screen, menu cursor, the value being edited), not frames.

---

## 4. Logic blocks: what exists and what is added

### 4.1 Already there

| Need | Block |
|---|---|
| Toggle on each press, set and reset (latch) | **Toggle** |
| If/else between two values (number, colour, text) | **Switch**, **Color switch**, **Text switch** |
| A comparison, with hysteresis in Expert | **Compare** |
| AND, OR, XOR, NAND, NOR over 4 inputs; NOT | **Logic**, **Not** |
| Let a value through or not | **Gate** |
| A pulse on on / off / change | **Edge** |
| Stages (speed levels), counting, holding | **Levels**, **Counter**, **Sample & hold** |
| On delay, off delay, timed pulse | **Delay**, **Timer pulse** |
| Replace a missing value | **Fallback** |
| Feedback loop | **Previous value** |
| Mapping, limits, smoothing, ramps, formulas | **Map range**, **Clamp**, **Smooth**, **Ramp**, **Deadband**, **Math**, **Expression** (Expert) |
| Fixed values | **Number**, **On/Off**, **Color**, **Text** |

### 4.2 Added

| Block | What it does | Example | Mode |
|---|---|---|---|
| **If / else if** | Up to 4 conditions, each with a value, plus "otherwise". The first condition that is on wins. Number, colour and text versions | Hot → 30 %, else battery low → 50 %, else the trigger level | Simple |
| **Choose by number** | Index 0–7 → one of up to 8 values (num, colour, text) | Mode 0/1/2 → three LED colours | Simple |
| **In range** | On while min ≤ value ≤ max, hysteresis in Expert | Temperature between 10 and 45 °C | Simple |
| **Timer** | Seconds while on; total running time; reset | "Ran 12 min", filter-change reminder | Simple |
| **Remember** | Keeps a number or on/off through power-off; written to flash at most every 10 s and when going to sleep | Last speed stage after switching on | Simple |
| **Sequence** | Up to 8 steps of value and duration, started by a pulse, optionally looping | Cleaning program: 100 % for 3 s, then 50 % | Simple |
| **Changed** | A pulse when a number changes by at least one step | Show the battery only on change | Simple |
| **Start** | One pulse after start and after a configuration loads (also an output of *Device status*) | Initialise a counter | Simple |
| **Dashboard switch / slider / button / choice** | A control on the dashboard (and in the device menu and the Settings tab), whose value goes into the graph and is kept on the device | "Turbo allowed" switch, LED brightness slider | Simple |
| **PID** | Setpoint, measurement → output, with anti-windup and limits | Constant motor speed from the tacho | Expert |
| **Rate of change** | Change per second | Detect a blocked nozzle (speed falls quickly) | Expert |
| **Peak hold** | Highest or lowest value since the reset | Maximum current of the last run | Expert |

**Search finds blocks by what people type.** Every block gets search words: "if", "wenn", "else", "latch",
"flip-flop", "variable", "memory", "timer". So "if" finds *If / else if*, *Switch* and *Compare*, and "variable" finds
*Dashboard switch*, *On/Off* and *Remember*.

---

## 5. Settings: concept

### 5.1 What is wrong today

- **Two kinds of value are mixed on one page without a clear difference.**
  - Configuration values preview live and need Apply.
  - Device values are saved at once.
- **Hardware facts look like everyday values.** "Number of LEDs" sits next to "LED brightness", and the motor type is
  only in the editor.
- **The page answers no question a person has**, such as "how fast", "what is built in" or "is it safe".

### 5.2 Principle: set values over defaults

- **The configuration defines which settings exist**, with their defaults, ranges and labels (the pins).
- **What a person changes while using the vacuum** (in Settings, on the dashboard or in the device menu):
  - becomes a **set value**;
  - takes effect at once and is **saved on the device at once**, per configuration, in `/cfg/<id>.values.json`;
  - needs no Apply and never rewrites the configuration (I7).
- **The editor shows both:** "Speed levels: 30 / 60 / 100 (default) · set: 40 / 70 / 100", with *Use as default* and
  *Reset*.
- **Apply in the editor keeps set values** whose setting still exists and fits its range. A value that no longer fits
  is dropped, with a notice.
- **During a preview,** set values apply to the preview too. A setting the preview removes is kept on the device
  until an Apply drops it.

### 5.3 Structure

The sections follow what someone wants to do. There is a list on the left (on a phone: a list, then a detail page), a
search field over all settings, and every row has a label, a control with its unit, an "i" text, a *Reset to default*
when set, and a scope line.

| Section | Contents | Saving |
|---|---|---|
| **Use** ("Settings of *Default*", with a configuration switcher) | The configuration's settings, grouped as the configuration groups them (e.g. Speed, Light, Display), plus its dashboard controls | Set values, saved at once; *Reset all to defaults* |
| **My vacuum** (hardware) | Motor (type/protocol, logic level, pulses per turn), battery (cells, chemistry), brush fitted, LED strip (count, colour order), buttons fitted, Qwiic and J40 modules found, with a link to the editor | Device-wide, saved at once. The configurations read these facts instead of each carrying them (§5.4) |
| **Safety** | Current limit, battery cut-off, temperature limit, each with a one-line explanation and the reason for its range | Device-wide. Simple shows the values and "Change in Expert mode"; Expert edits with a confirmation for values above the default |
| **Device** | Name, Bluetooth (with plain words: "Visible always / for 2 minutes after a press / never"), sleep, firmware version and update, configurations (switch, rename, duplicate, export, import, delete), the device log (Expert), factory reset | Device-wide |
| **App** | Design, theme, Simple/Expert, follow AI, the AI connection (desktop: MCP address, *Set up Claude*) | This app, saved at once |

- **Offline:** *App* works; the device sections show the last known values, read-only, with "Connect to change".
- **The footer's Appearance popover stays** as a shortcut to *App*.

### 5.4 Hardware facts move to "My vacuum" (migration)

- **Which parameters move.** Node parameters that describe the hardware, not its use, are marked `"hardware": true`
  in the descriptor: the motor protocol, logic level, pulses per turn, the LED count and colour order.
- **Where their value comes from.** The value comes from the device's hardware profile (`/sys/hardware.json`). A
  configuration carries one only as an override (Expert).
- **Existing configurations:** on loading, their values become the profile once, if the profile is empty. A value that
  differs from an existing profile stays an override, and the problems bar reports it.
- **The point:** switching configurations can no longer change the motor type by accident.

---

## 6. Milestones

These are revised after the review: screens first, because they need no new hardware and J40 is not populated.
Actuators are split out. Each milestone is one commit, reviewed.

| | Milestone | Content |
|---|---|---|
| M17 | Set values and settings | `/cfg/<id>.values.json` and the protocol for it, the Settings sections (Use, My vacuum, Safety, Device, App), the hardware profile and its migration, dashboard controls |
| M18 | Screens and the device menu | Port `show_if`, the screen types per display, up to 4 screens with *Show screen*, the renderer with fonts and icons, the mirror and preview, chord recognition, the menu, button ownership, the motor inhibit with its display note |
| M19 | Logic blocks | §4.2 and the search words |
| M20 | Node editor | §9 completed, with e2e tests for every interaction |
| M21 | Buses | SPI/UART HAL, the UART1 hand-over, RS-485, resources, declarative ops, fakes, raw MCP tools, example drivers (MH-Z19, MAX31855, SSD1306 and ST7735 on SPI) |
| M22 | Actuators | §2.5: safe bytes, TX gating, the arm dialog, examples (a Modbus relay board) |
| M23 | Custom blocks: runtime | Spike (clang in the WebView, WAMR in Emscripten) first, then WAMR with metering, `drvvm` + `iosched` hand-off, package transfer with hash, the native back end, `caznic-tool driver` |
| M24 | Custom blocks: AI and examples | `drivers_build`, the guide's code section, `icm20948_fusion`, `bno085`, `pid` |
| M25 | Review pass | As M16, in both designs, in Simple and Expert |

---

## 7. Risks and things to verify

- **WAMR on the S3:** size, speed from PSRAM, and that metering works in the fast interpreter (the spike).
- **clang in the WebView:** memory and compile time.
- **BNO085 clock stretching** with the IDF I2C master.
- **J40 is not populated:** buses and actuators need a soldered header before any hardware test.
- **The eFuse to silence ROM output** is irreversible (D2).
- **Screens validation lives twice,** in the app and on the device (I7), so both need budget and parity tests.

## 8. Not in scope

- C++ in code blocks.
- Pins and interrupts for blocks.
- A free pixel layout and the storyboard (§3.4).
- Screens on the RGB matrix beyond its modes.
- A second I2C bus.

## 9. Node editor: interaction specification and gaps

### 9.1 Rules

The table was checked against the code and by hand in the simulator in December 2026; M20 built the missing rows.
Each row has an e2e test, with the mouse and with touch emulation (`shells/web/e2e/editor.spec.ts`).

| Situation | Behaviour (target) | Since M20 |
|---|---|---|
| **Output port** | Any number of wires (fan-out). A small number shows how many when there are more than 1. Filled when wired; a bool output also glows while true | yes |
| **Input port** | Exactly one wire. A filled glyph when wired, a ring when free | yes |
| **Which types fit** | num and bool convert into each other and into text; color and text only into their own type. Unchanged | yes |
| **Collecting inputs** (new) | Logic "Any of / All of" and Math "Sum / Min / Max" get one wide input that takes up to 8 wires, drawn as a pill. The only place where several wires end at one point | yes: Logic has inputs A–H as *Inputs*, the new Sum / Min / Max has *Values*; port key `group` |
| **Dragging a new wire** | From an output or from any input. Fitting ports stay, the others dim, the one under the pointer grows. Snap radius 24 px (40 px on touch). The canvas pans when the pointer reaches its edge. Releasing over a module's body connects to its first free fitting port | yes; a drop on a module's body says where it goes ("connects to Mix › A") or "No free input here fits" |
| **Drop on an occupied input** | Replaces the old wire. While hovering, the old wire turns dashed and "replaces Speed › Value" appears; one undo step | yes |
| **Drop on empty canvas** | Opens the add menu, "Modules that fit this port"; the new module is connected | yes |
| **Drag starting at a connected input** | Picks up its wire: it can be dropped on another input, or removed by dropping it on empty canvas | yes, also with a finger |
| **Move a wire end** | Grab either end and drop it on another fitting port; one undo step | yes with the mouse; with a finger: pick the wire up at its input, or choose another source in the port menu or the inspector |
| **Remove a wire** | Click or tap it to select it (16 px hit area): a small bar on it with **Remove** and **Insert module**. Also Delete/Backspace, right-click → Remove, or drag its end into empty space | yes, also with a finger (tap, then the bar) |
| **Context menus** | Wire: Remove, Insert module. Port: Disconnect, Connect to… Module: Duplicate, Rename, Disconnect all, Delete. Canvas: Add module, Paste, Tidy up | yes: right-click, long-press, the menu key or Shift+F10 |
| **Loops** | A wire that would close a loop without "Previous value" is refused while dragging, with "Would make a loop – insert Previous value?"; dropping it anyway inserts one | yes: "Would make a loop – release to insert a Previous value"; where a Previous value cannot carry the type the line says so and the drop is refused. Remember breaks loops too (`breaks_loops`) |
| **Type mismatch** | Refused while dragging, with a line saying which types fit | yes, e.g. "Text does not go into number: a text output only goes into text inputs." |
| **Range mismatch** | The wire carries an "Insert Map range" badge | yes |
| **Self-connection** | Refused (also between two ports of one module: that is a loop) | yes, shown as a loop |
| **Insert into a wire** | Dragging a module onto a wire inserts it when its ports fit; the wire highlights first. Also from the wire's bar | yes, any module that fits; also from the wire's menu |
| **Delete a module** | Its wires go too; one undo step. Several modules: their count in the undo label | yes |
| **Copy, duplicate, paste** | The wires between the copied modules come along, wires from outside do not | yes |
| **Hover** | A wire shows its live value, type, range and the last 10 s. Hovering a port highlights its wires; a selected module highlights all of its wires | yes |
| **Keyboard** | Tab through the modules; Enter opens the inspector; arrow keys move. In the inspector each input has **Source** (a list of fitting outputs) and each output **Goes to**: the keyboard and screen-reader way to wire | yes; in the inspector a collecting input lists its sources and adds one with *Add a source…* |
| **Touch** | Long-press a port to drag a wire; tap a wire for its bar; two fingers pan and zoom | yes, with one change: a port drags at once, without a long-press, because waiting before every wire is slow; a long-press anywhere opens the context menu, as a right-click does |
| **Escape** | Cancels a wire being dragged, closes menus, then clears the selection | yes |
| **Simple mode** | Expert-only ports stay visible while a wire uses them | yes |
| **Hidden ports** (`show_if`, new with the screens) | A wired port that a parameter change would hide makes that change ask first and name the wires that go | yes: "Remove a wire?" names the wires; the change and the removal are one undo step |

### 9.2 Done means

- An e2e test for every row, with mouse and with touch emulation.
- Every action is one undo step.
- No interaction depends on a mouse alone.

## 10. Decisions for the owner

| | Question | Proposal |
|---|---|---|
| D1 | Order of the milestones | Settings → screens → logic → editor → buses → actuators → custom blocks (§6) |
| D2 | Silence the ROM's boot output on J40 permanently (a one-time eFuse, irreversible)? | No; actuators on J40 must tolerate it |
| D3 | Device menu: hold PLUS+MINUS 2 s; PLUS/MINUS move; TRIG edits/confirms; motor off while open | Yes |
| D4 | Values changed in Settings, on the dashboard or in the device menu are "set values", saved at once, never rewriting the configuration | Yes |
| D5 | Hardware facts (motor type, LED count …) move from the configurations to a device-wide "My vacuum" | Yes |
| D6 | Which SPI and UART sensors and actuators, and which complex modules (BNO085, GPS, servo, TFT), are on the bench? | — |
