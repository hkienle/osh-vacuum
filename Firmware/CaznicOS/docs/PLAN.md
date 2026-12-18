# CaznicOS – Master Plan

Firmware and configuration frontend for the open-source vacuum controller board (Main PCB V2, ESP32-S3-WROOM-1-N16R8).

- Location: `Firmware/CaznicOS/` in `hkienle/osh-vacuum`. Branch `caznic-os`, **one commit per milestone** (§11).
- Hardware reference: [ELEKTRONIK_V2_ERKLAERUNG.md](../../../Hardware/v2/ELEKTRONIK_V2_ERKLAERUNG.md),
  [Main PCB](../../../Hardware/v2/Main%20PCB/README.md), [HMI PCB](../../../Hardware/v2/HMI%20PCB/README.md).
- CaznicOS is a separate project. Register sequences, the board render and the geometry were taken from
  `Firmware/osh-v2-test-firmware/` as knowledge and are **copied**, never imported or linked.
- Development has **no access to hardware**. Everything is built and tested against a simulator that runs the real
  firmware core (§7.9, §10). Hardware is only touched in the final smoke test by the owner (§10.5).

Status words used in this document: **verified** = checked against a primary source while writing this plan (December
2026); **to verify** = believed true, must be confirmed in the named milestone before relying on it.

---

## 1. Goals, non-goals, glossary

### 1.1 Goals

1. **Standalone firmware (ESP-IDF 6.0.1, C).** After flashing, the board runs the vacuum with nothing connected.
2. **Parametric behaviour.** What the device does is a node graph stored on the device. No behaviour is hard-coded;
   only safety and hardware sequencing are.
3. **One React UI, two shells** that look and behave the same: a static web app (`caznic.xyz`, Web Serial, Web
   Bluetooth, browser flashing) and a Tauri v2 desktop app (macOS, Windows) that additionally hosts an MCP server.
4. **Everything a user can do, an LLM can do through MCP**, visibly in the UI, through the same code path.
5. **Drivers as single files.** A third party adds an I2C device with one JSON file, locally or by pull request; an
   LLM can write, test and install one over MCP without reflashing.
6. **Maintainable.** Small modules with one job, documented interfaces, tests that run without hardware.

### 1.2 Non-goals (version 1)

- Wi-Fi, cloud, accounts, OTA over the air (updates go over USB; the partition table is OTA-ready).
- Switching configurations on the device itself (done from the app with one click).
- Free GPIO programming, a scripting language on the device, SPI devices, DShot.
- The test suite's Python backend, PASS/FAIL test flows and reports.
- Linux desktop build and mobile apps (nothing in the design prevents them).
- Closed-loop RPM control. A `PID` node can be added later without architectural change.

### 1.3 Glossary

| Term | Meaning |
|---|---|
| **Node type** | A kind of block the graph can contain (e.g. `map_range`, `motor`, `drv:sht40`). Described by a *descriptor*: ports, parameters, UI hints. Implemented natively in C or generated from a driver file. |
| **Node** | One instance of a node type in a configuration, with an id, parameter values and a canvas position. |
| **Module** | User-facing word for a node. *Input module* = produces values (sensor, button). *Output module* = consumes values (motor, LEDs, display). *Logic module* = transforms values. The UI says "module"; code says "node". |
| **Port** | A typed connection point of a node: **input port** (left) or **output port** (right). |
| **Link** | A connection from one output port to one input port. |
| **Parameter** | A static value of a node, edited in the inspector (LED count, PWM frequency). Not connectable. |
| **Configuration** | A named graph (nodes, links, pinned settings) as one JSON document. Several are stored on the device; one is *active*. |
| **Preview** | The graph currently running in RAM when it differs from the stored active configuration. **Apply** stores it. |
| **Driver** | A JSON file that describes one I2C device completely and turns it into a node type `drv:<id>`. Interpreted on the device. |
| **Native node** | A node type written in C and compiled into the firmware (on-board hardware, logic nodes, complex devices). |
| **Catalog** | The list of all node type descriptors the device currently offers (native + bundled drivers + installed drivers). The device is the source of truth; the app renders the palette from it. |
| **Resource** | A piece of hardware only one node may own (motor signal, brush output, an LED pixel range, an I2C address). |
| **Service** | Firmware module that owns hardware and its sequencing (motor state machine, power rails, I2C bus). Nodes talk to services, never to pins. |
| **Core** | The portable part of the firmware (no ESP-IDF includes): graph runtime, driver interpreter, services logic, protocol. Compiles for ESP32, for the host (tests) and to WebAssembly (simulator). |
| **HAL** | The narrow interface between core and a platform (`hal.h`). Three implementations: `esp32`, `host`, `wasm`. |
| **Link (transport)** | USB or BLE connection between app and device. To avoid confusion with graph links, code calls this `transport` on the app side and `link` only inside `firmware/.../link/`. |
| **App API** | The typed command registry of the React app. The UI and the MCP bridge both call it; nothing else mutates state. |
| **Shell** | The thin host around the shared React app: `web` (browser) or `desktop` (Tauri). |
| **Simple / Expert** | Global display mode. Simple shows function; Expert adds nets, GPIOs, addresses, raw values and developer tools. |

---

## 2. Folder and file tree

```
Firmware/CaznicOS/
├── README.md                         What CaznicOS is, quick start for users and for developers
├── LICENSE                           Licence text (see open question Q1)
├── CONTRIBUTING.md                   Code style, commit rules, how to add a node / a driver, review checklist
├── package.json                      npm workspaces root; scripts: dev, build, test, lint, sim:build

├── .editorconfig / .clang-format     Formatting rules (C style of the house, see §3.11)
├── .github/workflows/                CI (referenced from the repo root workflow dir, see §8.8)
│   ├── core.yml                      Host tests, driver checks, WASM build
│   ├── firmware.yml                  idf.py build for esp32s3, size report, firmware artifacts
│   ├── app.yml                       Lint, type check, unit tests, Playwright against the simulator, web build
│   ├── desktop.yml                   Tauri build for macOS and Windows, cargo test
│   └── release.yml                   Tag caznicos-v<version>: firmware, web app and desktop apps as one release
│
├── docs/
│   ├── PLAN.md                       This document
│   ├── ARCHITECTURE.md               Short tour: layers, data flow, where to change what (written in M0, kept current)
│   ├── PROTOCOL.md                   Link protocol reference (from §6)
│   ├── DRIVERS.md                    Driver authoring guide (from §5); also served to LLMs over MCP
│   ├── NODES.md                      Node catalog reference, generated by `caznic-tool catalog --md`
│   ├── CONFIG-FORMAT.md              Configuration JSON reference (from §4.7)
│   ├── DESIGN.md                     Design system and UX rules (from §9)
│   ├── MCP.md                        MCP tool list and client setup (from §8)
│   └── HARDWARE-SMOKE-TEST.md        Checklist for the first run on a real board (from §10.5)
│
├── schema/
│   ├── driver-1.schema.json          JSON Schema of the driver file format
│   └── config-1.schema.json          JSON Schema of the configuration format
│
├── drivers/                          One JSON file per I2C device; single source for firmware, app and CI
│   ├── sht40.json  veml7700.json  lps33hw.json  vl6180x.json  icm20948.json  mpr121.json
│   ├── seesaw_neoslider.json  seesaw_encoder.json  pcf8574.json  st25dv16k.json
│   └── ssd1306_128x64.json  ssd1306_128x32.json  sh1107_128x128.json
│
├── configs/                          Example configurations, validated in CI
│   ├── default.json                  Built into the firmware as the factory configuration
│   ├── laser-input.json
│   └── encoder-and-temperature.json
│
├── firmware/                         ESP-IDF project
│   ├── CMakeLists.txt                Project file, embeds drivers/ and configs/default.json
│   ├── build.sh                      Activates the EIM install of ESP-IDF 6.0.1; build / flash / monitor
│   ├── sdkconfig.defaults            Target, flash, PSRAM, NimBLE, console, FreeRTOS settings
│   ├── partitions.csv                Partition table, 16 MB: the one the build uses (§3.6)
│   ├── partitions-8mb.csv            Layouts for 8 and 4 MB chips, generated at copy time (§3.6)
│   ├── partitions-4mb.csv
│   ├── main/
│   │   ├── CMakeLists.txt
│   │   ├── idf_component.yml         Managed components: cJSON, led_strip, littlefs
│   │   ├── main.c                    app_main: boot sequence (§3.7), creates the tasks
│   │   └── tasks.c / tasks.h         The FreeRTOS tasks; each only calls core step functions
│   └── components/
│       ├── core/                     PORTABLE. No ESP-IDF or FreeRTOS includes. Built for esp32, host and wasm.
│       │   ├── CMakeLists.txt        Dual-use: idf_component_register on ESP-IDF, plain library otherwise
│       │   ├── include/caznic/       Public headers of the core (one per module below)
│       │   ├── base/
│       │   │   ├── value.c/.h        Port value type (num, bool, color, text) and conversions
│       │   │   ├── err.c/.h          Error codes and error detail list
│       │   │   ├── json.c/.h         Thin cJSON helpers (typed getters, bounded builders)
│       │   │   ├── expr.c/.h         Expression compiler and evaluator (drivers and `expression` node)
│       │   │   └── hexbytes.c/.h     Hex / byte-template parsing
│       │   ├── hal/
│       │   │   └── hal.h             The HAL interface (§3.3). Header only; implemented by a platform
│       │   ├── services/
│       │   │   ├── rails.c/.h        Power rails 3V3_EXT / 5V_EXT with reference counting and dependencies
│       │   │   ├── safety.c/.h       Safety state machine, limits, stop latch, output inhibit (§3.8)
│       │   │   ├── motor.c/.h        Motor state machine: arm, run, coast-down, switch-off; tacho
│       │   │   ├── motor_proto.h     Interface of a motor signal protocol
│       │   │   ├── motor_pwm.c       Protocol: duty PWM
│       │   │   ├── motor_servo.c     Protocol: servo PWM (RC ESC)
│       │   │   ├── motor_xiaomi.c    Protocol: Xiaomi G-series UART (experimental)
│       │   │   ├── brush.c/.h        Brush output
│       │   │   ├── battery.c/.h      INA237 setup, readings, charge estimate
│       │   │   ├── ntc.c/.h          NTC conversion, open/short detection
│       │   │   ├── buttons.c/.h      Debounce, click / long press, virtual presses
│       │   │   ├── leds.c/.h         Pixel buffer, ranges, brightness and current limit
│       │   │   ├── statled.c/.h      STAT LED: node-driven or system blink codes
│       │   │   ├── i2cbus.c/.h       Bus access with mux, per-address guard, error counters, scan
│       │   │   ├── gfx.c/.h, font5x7.c, fonts.c, icons.c  Monochrome framebuffer, text, digits, icons, bars
│       │   │   └── storage.c/.h      Configurations, drivers and settings on the file system
│       │   ├── graph/
│       │   │   ├── node.h            Node type descriptor and vtable (§4.4)
│       │   │   ├── catalog.c/.h      Registry of node types; descriptor → JSON
│       │   │   ├── config.c/.h       Configuration JSON → validated in-memory model
│       │   │   ├── validate.c/.h     All validation rules (§4.6)
│       │   │   ├── compile.c/.h      Model → executable graph (topological order, bindings, resources)
│       │   │   ├── runtime.c/.h      Tick, hot swap with state carry-over, overrides, parameter updates
│       │   │   └── resources.c/.h    Resource table and conflict check
│       │   ├── nodes/                One file per node type (or per small family)
│       │   │   ├── node_list.def     X-macro list of all native node types (the registration point)
│       │   │   ├── in_button.c  in_battery.c  in_ntc.c  in_chip_temp.c  in_device.c
│       │   │   ├── out_motor.c  out_brush.c  out_led_strip.c  out_status_led.c
│       │   │   ├── src_constant.c  src_oscillator.c
│       │   │   ├── math_map_range.c  math_math.c  math_clamp.c  math_smooth.c  math_ramp.c
│       │   │   ├── math_deadband.c  math_accumulate.c  math_expression.c
│       │   │   ├── logic_compare.c  logic_logic.c  logic_not.c  logic_gate.c  logic_select.c
│       │   │   ├── logic_toggle.c  logic_edge.c  logic_delay.c  logic_pulse.c  logic_hold.c
│       │   │   ├── logic_counter.c  logic_levels.c  logic_previous.c  logic_fallback.c
│       │   │   ├── color_gradient.c  color_hsv.c  text_format.c
│       │   │   └── native/is31fl3741.c   Native driver example: 13×9 RGB matrix
│       │   ├── driver/
│       │   │   ├── drv_model.h       In-memory form of a loaded driver
│       │   │   ├── drv_load.c/.h     Driver JSON → model, with all static checks
│       │   │   ├── drv_exec.c/.h     Op interpreter (§5.4)
│       │   │   ├── drv_node.c/.h     Adapter: a loaded driver as a node type (`drv:<id>`)
│       │   │   ├── drv_display.c/.h  Display profile: framebuffer, init, flush
│       │   │   └── drv_registry.c/.h Bundled + installed drivers, versions, catalog updates
│       │   └── link/
│       │       ├── frame.c/.h        Line framing, RX reassembly, TX queue with priorities
│       │       ├── proto.c/.h        Request dispatch, responses, error mapping
│       │       ├── cmd_sys.c  cmd_cfg.c  cmd_graph.c  cmd_live.c  cmd_i2c.c  cmd_drv.c  cmd_xfer.c
│       │       └── telemetry.c/.h    Subscriptions, value frames, system frames, events
│       └── port_esp32/               The only code that includes ESP-IDF headers
│           ├── board.h               Pin map and fixed constants of Main PCB V2
│           ├── hal_gpio.c            Rails, MOT_EN, BRUSH_EN, STAT, buttons, fault ISR
│           ├── hal_motor.c           LEDC and UART on IO17/IO18, PCNT tacho on IO16
│           ├── hal_i2c.c             I2C master on IO8/IO9
│           ├── hal_adc.c             NTC on ADC1_CH3, chip temperature sensor
│           ├── hal_leds.c            WS2812 via RMT (led_strip component)
│           ├── hal_fs.c              LittleFS mount and file operations
│           ├── hal_time.c            Time, delays, mutexes, critical sections
│           ├── hal_sys.c             Reset, deep sleep with ext1 wake, chip info, RTC boot counter
│           ├── link_usb.c            USB-Serial-JTAG byte stream
│           └── link_ble.c            NimBLE Nordic UART service
│
├── sim/                              Everything that runs the core without hardware
│   ├── CMakeLists.txt                Builds core + port_host for: tests, caznic-tool, WASM module
│   ├── port_host/
│   │   ├── hal_host.c                HAL on a virtual clock; no real waiting
│   │   ├── plant.c/.h                Simulated physics: battery, motor/tacho, current, NTC, faults
│   │   ├── fake_i2c.c/.h             Fake bus: INA237 model + devices replayed from driver test vectors
│   │   ├── fs_host.c                 File system on a directory (native) or MEMFS/IDBFS (WASM)
│   │   └── sim_cmds.c                `sim.*` protocol commands (only in simulator builds)
│   ├── tests/                        Unity test suites (§10.1)
│   │   ├── test_expr.c  test_value.c  test_config.c  test_validate.c  test_runtime.c  test_nodes_*.c
│   │   ├── test_drv_load.c  test_drv_exec.c  test_drivers_bundled.c
│   │   ├── test_motor.c  test_safety.c  test_leds.c  test_buttons.c
│   │   └── test_proto.c  test_xfer.c  test_storage.c
│   ├── tool/caznic_tool.c            CLI: check-driver, check-config, catalog, run (protocol on stdio/TCP)
│   ├── wasm/
│   │   ├── sim_main.c                Exported: sim_init, sim_step, sim_rx (+ RX buffer), sim_speed, sim_stop; TX to Module.onTx
│   │   └── build.sh                  Emscripten build → sim/js/wasm/caznic-sim.{mjs,wasm} (not checked in)
│   └── js/                           npm package `@caznic/sim`
│       ├── package.json
│       └── src/                      core.ts (typed module), worker.ts + worker-transport.ts (browser, desktop webview),
│                                     in-process.ts + node.ts (Vitest, scripts), clock.ts (real-time slots)
│
├── app/                              Shared React application, npm package `@caznic/app`
│   ├── package.json  tsconfig.json  vitest.config.ts
│   └── src/
│       ├── index.ts                  Public entry: `mountApp(root, platform)`
│       ├── platform.ts               `Platform` interface a shell implements (§7.2)
│       ├── protocol/
│       │   ├── messages.ts           zod schemas and types of every request, response and event
│       │   ├── framing.ts            Line splitter / joiner, chunked transfer helper
│       │   └── errors.ts             Error codes → user-facing text
│       ├── transport/
│       │   ├── transport.ts          `Transport` interface: open, close, write(bytes), onBytes, onClose
│       │   └── sim-transport.ts      Transport backed by `@caznic/sim`
│       ├── device/
│       │   ├── client.ts             Request/response matching, timeouts, heartbeats, reconnection
│       │   ├── session.ts            Handshake, catalog sync, subscriptions, driver auto-install
│       │   └── transfer.ts           Large payload upload / download
│       ├── model/
│       │   ├── catalog.ts            Node type descriptors (types + lookups)
│       │   ├── graph.ts              Configuration model, pure edit operations
│       │   ├── validate.ts           Client-side validation (mirror of the fast device rules)
│       │   ├── layout.ts             Auto layout of a graph
│       │   ├── settings.ts           Derives the Settings tab from a configuration + catalog
│       │   └── migrate.ts            Configuration format migrations
│       ├── state/
│       │   ├── store.ts              Zustand store: connection, device, catalog, configs, graph, ui
│       │   ├── live.ts               Telemetry buffers outside React (ring buffers, selectors)
│       │   └── history.ts            Undo / redo of graph edits
│       ├── api/
│       │   ├── registry.ts           App API: command definition, registration, execution, activity log
│       │   ├── commands/             One file per group: connection, device, catalog, configs, graph,
│       │   │                         live, i2c, drivers, firmware, ui
│       │   └── manifest.ts           Registry → tool manifest (name, description, JSON Schema) for MCP
│       ├── ui/
│       │   ├── tokens.css  base.css  Design tokens and global styles
│       │   ├── components/           Buttons, Segmented, Field, NumberField, Toggle, Select, InfoDot, Tooltip,
│       │   │                         Dialog, Drawer, Toast, Tabs, Badge, Meter, EmptyState
│       │   ├── shell/                AppFrame, Header, ConfigSwitcher, LinkChip, StopButton, ActivityFeed
│       │   ├── connect/              ConnectScreen, FlashFlow, McpPanel
│       │   ├── dashboard/            Dashboard, BoardView, board/ (render, geometry, connectors), LiveColumn,
│       │   │                         HardwareControls, widgets/ (one file per widget kind)
│       │   ├── editor/               GraphEditor, NodeView, Port, Wire, Palette, Inspector, ParamField,
│       │   │                         AddMenu, ProblemsBar
│       │   ├── settings/             SettingsScreen, groups
│       │   └── device/               DevicePanel: configurations, drivers, I2C tools, log, simulator panel
│       └── assets/                   Fonts, board-top.webp, icons
│
├── shells/
│   ├── web/                          Static web app for caznic.xyz
│   │   ├── index.html  vite.config.ts  package.json
│   │   ├── public/firmware/          Firmware binaries + manifest.json shipped with the site
│   │   └── src/
│   │       ├── main.ts               Builds the web Platform and mounts the app
│   │       ├── serial-transport.ts   Web Serial
│   │       ├── ble-transport.ts      Web Bluetooth (Nordic UART)
│   │       ├── flasher.ts            esptool-js flashing
│   │       └── sw.ts                 Service worker (offline)
│   └── desktop/                      Tauri v2 app
│       ├── package.json  vite.config.ts
│       ├── src/
│       │   ├── main.ts               Builds the desktop Platform and mounts the app
│       │   ├── native-transport.ts   Transport over Tauri commands and channels
│       │   ├── flasher.ts            Calls the native flasher
│       │   └── mcp-host.ts           Sends the tool manifest to Rust, answers tool calls via the App API
│       └── src-tauri/
│           ├── Cargo.toml  tauri.conf.json  capabilities/default.json  Info.plist (Bluetooth usage text)
│           ├── resources/firmware/   Firmware binaries + manifest.json bundled into the app
│           └── src/
│               ├── main.rs / lib.rs  Tauri setup, command registration, `mcp-stdio` sub-command
│               ├── transport/mod.rs  Common trait, open/close/write commands, RX channel
│               ├── transport/serial.rs   `serialport`
│               ├── transport/ble.rs      `btleplug`, Nordic UART
│               ├── flash.rs          `espflash` as a library, progress events
│               ├── mcp/server.rs     `rmcp` streamable HTTP server on 127.0.0.1
│               ├── mcp/bridge.rs     Tool manifest store, call → webview → result
│               ├── mcp/stdio.rs      stdio ↔ HTTP proxy for clients that only start local commands
│               └── mcp/install.rs    Snippets, deep links, optional write to client config files
│
└── tools/
    ├── gen-catalog.mjs               Runs caznic-tool, writes app/src/assets/catalog.json and docs/NODES.md
    ├── check-drivers.mjs             Schema validation (ajv) + `caznic-tool check-driver` for every driver
    ├── copy-firmware.mjs             Copies firmware build output + manifest (16/8/4 MB layouts) into both shells
    ├── esp-image.mjs                 Partition table binary (as gen_esp32part.py) and bootloader flash size patch
    ├── ensure-firmware.mjs           Before a desktop build: refreshes the bundled firmware from firmware/build
    └── board/                        Notes and script to regenerate the board render and geometry from KiCad
```

Top-level rule: `firmware/components/core` and `app/src` each depend on nothing platform-specific. Platform code is
confined to `port_esp32`, `sim/port_host`, `shells/web/src` and `shells/desktop`.

---

## 3. Firmware architecture

### 3.1 Layers

```
┌──────────────────────────────────────────────────────────────────────────────────────────┐
│ link/       frame · proto · commands · telemetry                  (talks to everything below) │
├──────────────────────────────────────────────────────────────────────────────────────────┤
│ graph/      catalog · config · validate · compile · runtime · resources                      │
│ nodes/      native node types            driver/   JSON drivers as node types                │
├──────────────────────────────────────────────────────────────────────────────────────────┤
│ services/   safety · motor · brush · rails · battery · ntc · buttons · leds · statled         │
│             i2cbus · gfx · storage                                                           │
├──────────────────────────────────────────────────────────────────────────────────────────┤
│ hal/hal.h   one header, semantic board functions                                             │
╞══════════════════════════════════════════════════════════════════════════════════════════╡
│ port_esp32 (ESP-IDF drivers)        │ sim/port_host (virtual clock, plant, fake I2C)          │
└──────────────────────────────────────────────────────────────────────────────────────────┘
```

Dependency rules, enforced by include paths:

- A layer includes only layers below it. `nodes/` and `driver/` never include `hal.h`; they use services.
- `safety` is below `graph`: it does not know that a graph exists. It gates what the services may do.
- Only `port_esp32` includes ESP-IDF or FreeRTOS headers. The core gets time, locks and I/O through `hal.h`.
- The core is written as **step functions** (`runtimeTick()`, `ioStep()`, `safetyStep()`, `linkStep()`). Tasks on the
  ESP32 and the loop in the simulator call the same functions; this is what makes the simulator run real code.

### 3.2 Why a portable core

The implementer cannot test on hardware. Three options were considered for the simulated device:

| Option | Verdict |
|---|---|
| TypeScript re-implementation of the firmware behaviour | Rejected. Two implementations of graph semantics, node catalog and driver interpreter drift apart; the simulator would prove nothing about the firmware. |
| ESP-IDF `linux` target or QEMU | Rejected. The linux target lacks most peripheral drivers (to verify, not needed); QEMU for ESP32-S3 does not model the board. Both are slow to iterate and cannot run in the browser. |
| **Portable C core + HAL, compiled natively (tests, CLI) and to WebAssembly (simulator in the app)** | **Chosen.** Roughly 90 % of the firmware lines are core. The simulator, the unit tests, the CI driver checks and the real device execute the same graph runtime, driver interpreter, services and protocol code. Cost: discipline about includes and one small HAL. |

What the simulator does **not** cover is `port_esp32` (about 1 200 lines of thin wrappers). That code is kept free of
logic, reuses calls already proven in the test suite on this board (LEDC, UART with inverted RX, PCNT, RMT, ADC, I2C,
NimBLE NUS, fault ISR), is compile-checked in CI, and is exactly what the hardware smoke test (§10.5) targets.

Toolchain: Apple clang + CMake + Ninja are present (host build). Emscripten 7 is installed via `brew install emscripten`
or `emsdk` (CI: `mymindstorm/setup-emsdk`). If Emscripten causes trouble, the fallback is `caznic-tool run --tcp` plus a
WebSocket bridge in the Vite dev server; the app-side `Transport` is the only thing that changes.

### 3.3 HAL (`hal/hal.h`)

Semantic, board-level functions; no pin numbers above the HAL. Complete list:

| Group | Functions |
|---|---|
| Time, sync | `halNowMs()`, `halNowUs()`, `halDelayMs(ms)`, `halDelayUs(us)`, `halMutexCreate/Lock/Unlock`, `halCriticalEnter/Exit` |
| Rails | `halRailSet(rail, on)` for `RAIL_3V3_EXT`, `RAIL_5V_EXT`; `halRailGet(rail)` |
| Power outputs | `halMotorEnable(on)` (IO42: battery to J20 **and** V_MOT), `halBrushEnable(on)` (IO45), `halOutputsKill()` (ISR-safe, both low) |
| Fault line | `halFaultLineLow()` (level of PWR_FLT_N), `halFaultSetHandler(fn)` (called from ISR context after the kill) |
| Motor signal | `halMotorSigMode(mode)` (`OFF`, `PWM`, `UART`), `halMotorPwm(freq_hz, duty_0_1)`, `halMotorUartConfig(baud, parity)` (RX inverted inside the HAL), `halMotorUartWrite(buf, n)`, `halMotorUartRead(buf, max)` |
| Tacho | `halTachoCount()` (monotonic edge counter) |
| Buttons | `halButtonRaw(btn)` for `BTN_TRIG`, `BTN_PLUS`, `BTN_MINUS`, `BTN_BOOT` |
| Status LED | `halStatLed(on)` |
| LED strip | `halLedsWrite(const uint8_t *grb, count)` |
| Analog | `halNtcMillivolts(&mv)`, `halChipTempC(&c)` |
| I2C | `halI2cXfer(addr, w, wn, r, rn)` (write, read or write-then-read with repeated start), `halI2cSetSpeed(hz)`, `halI2cRecover()`, `halI2cLineLevels(&sda, &scl)` |
| Files | `halFsRead(path, buf, max, &n)`, `halFsWrite(path, buf, n)` (atomic: temp file + rename), `halFsRemove`, `halFsList(dir, cb)`, `halFsFree(&total, &used)` |
| Link | `halLinkWrite(link, buf, n)` returns bytes accepted; `halLinkConnected(link)`; RX is pushed by the port via `linkRxBytes(link, buf, n)` |
| System | `halReset(mode)`, `halSleep()` (deep sleep, wake on buttons), `halWakeCause()`, `halChipInfo(&info)`, `halBootCounterGet/Set` (survives reset), `halLog(level, text)` |

### 3.4 Tasks, priorities, timing

All tasks live in `firmware/main/tasks.c` and contain no logic beyond calling a step function at a period.

| Task | Prio | Core | Period | Calls | Stack |
|---|---|---|---|---|---|
| Fault ISR (GPIO39 falling, IRAM) | – | – | event | `halOutputsKill()` inline (direct register write), sets a flag | – |
| `safety` | 22 | 1 | 10 ms | `safetyStep()`: fault flag, limits, watchdog of `control`, stop latch | 4 k |
| `control` | 20 | 1 | 10 ms (100 Hz) | `buttonsStep()`, `runtimeTick()`, `motorStep()`, `brushStep()`, `statledStep()` | 6 k |
| `sense` | 15 | 1 | 10 ms | `senseStep()`: battery and motor current (INA237, 20 Hz). Its own task, so a module init on the bus (up to about a second) never delays current sensing; the bus is locked per transfer, not per sequence | 3 k |
| `io` | 10 | 1 | 5 ms scheduler slot | `ioStep()`: NTC (10 Hz), driver init/poll/write per schedule, display flush (≤ 10 Hz), LED strip refresh when dirty (≤ 50 Hz) | 8 k |
| `link` | 8 | 0 | 5 ms | `linkStep()`: RX lines → dispatch, telemetry and event TX, storage writes | 16 k |
| `drvvm` | 10 | 1 | 2 ms | `drvvmStep()` (M23): runs the queued code-block jobs (start, poll, write, safe, stop; `drv.check` and `drv.test` runs). Shares io's priority and core and is time-sliced with it, so a long VM call never starves io | 24 k |
| NimBLE host, esp_timer | default | 0 | – | – | – |
| esp_timer watchdog (100 ms) | – | – | 100 ms | If `control` has not ticked for 300 ms → `halOutputsKill()` | – |

Timing rules:

- **Graph tick: 100 Hz.** Budget 2 ms per tick for 64 nodes (float math only; no I/O inside a tick). The tick time is
  measured and reported (`sys.tick_us`, `sys.tick_max_us`). An overrun (> 8 ms) raises a warning event.
- **Nothing in a tick blocks.** Nodes read the latest sample from services and write targets to services.
- **Sensors are polled by `io`**, each driver at its declared `every_ms` (minimum 10 ms). Sequences run to completion
  one after another; a `wait` inside a sequence yields the CPU but not the I/O queue. Each device has a measured cycle
  time; if a period cannot be met the node reports `overrun` and the poll rate degrades gracefully.
- **I2C access is serialised** by a mutex in `i2cbus` taken per transaction, so INA237 readings interleave with driver
  sequences.
- A sample older than `max(3 × every_ms, 250 ms)` is **stale** and the port becomes invalid (§4.3).
- Shared data between tasks: a node's sensor outputs are a small struct copied under a short critical section;
  the compiled graph pointer is swapped at a tick boundary (§4.3).

### 3.5 Memory

- Internal RAM: task stacks, compiled graph (node array, value slots, node state, about 64 × 96 B + state), ISR data,
  LED pixel buffer, NimBLE.
- PSRAM (8 MB, octal): all JSON documents and cJSON trees (cJSON hooks → `heap_caps_malloc(MALLOC_CAP_SPIRAM)`),
  transfer buffers, loaded driver models, display framebuffers, the catalog JSON cache, the event log ring (64 kB).
- `CONFIG_SPIRAM_USE_MALLOC=y`, `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=4096`. Core code calls `memAlloc(size, MEM_FAST |
  MEM_BIG)` from `base/` so the choice is explicit and the host build maps both to `malloc`.
- `CONFIG_SPIRAM_ECC_ENABLE=y` (hardware rule: module rated to 85 °C ambient only with PSRAM ECC). To verify in M7 that
  the option exists for this module in IDF 6.0.1; the usable size shrinks, which is irrelevant here.
- No allocation inside `runtimeTick()` or in ISR context. Compiling a graph allocates once; the old graph is freed
  after the swap.
- Static limits (compile-time constants in `caznic/limits.h`): 64 nodes, 160 links, 8 I2C driver instances, 256 LED
  pixels, 32 kB per configuration, 16 kB per driver file, 48 installed drivers, 16 configurations; since M23 also 6
  code blocks and 4 code packages per configuration and 196 608 bytes per code module.
- Code blocks (M23, §5.10): the VM's modules and instances live in PSRAM, at most 4 MiB together (`kVmHeapMax`);
  each instance has exactly 128 kB of linear memory. Allocations happen in the boot, link and `drvvm` tasks only.

### 3.6 Flash layout and storage

`partitions.csv` (16 MB flash, the Main PCB V2 module; OTA-ready so a later OTA feature needs no repartitioning):

```
# Name,   Type, SubType,  Offset,   Size
nvs,      data, nvs,      0x9000,   0x6000
otadata,  data, ota,      0xf000,   0x2000
phy_init, data, phy,      0x11000,  0x1000
ota_0,    app,  ota_0,    0x20000,  0x400000
ota_1,    app,  ota_1,    0x420000, 0x400000
storage,  data, littlefs, 0x820000, 0x400000
```

Flashing writes the bootloader (0x0), the partition table (0x8000), `ota_data_initial.bin` (0xf000) and the app
(0x20000). `storage` is never touched by a normal update, so configurations survive firmware updates. "Factory reset"
erases `storage`.

**Smaller chips.** Any ESP32-S3 with 4 MB flash or more is accepted; each size gets its own layout, picked by the
flasher from the flash size it detects (the largest layout that fits; 32 MB chips get the 16 MB layout):

| Flash | App slots (`ota_0`, `ota_1`) | `storage` | CSV |
|---|---|---|---|
| 16 MB | 2 × 4 MB | 4 MB | `partitions.csv` |
| 8 MB | 2 × 3 MB (0x20000, 0x320000) | 1.9 MB (0x620000) | `partitions-8mb.csv` |
| 4 MB | 2 × 1.5 MB (0x20000, 0x1a0000) | 896 kB (0x320000) | `partitions-4mb.csv` |

- Every layout starts the same (nvs, otadata, phy_init, `ota_0` at 0x20000), so the app and `ota_data_initial.bin`
  are one image for all sizes. Only the partition table and the bootloader differ.
- The flash driver takes the chip size from the **bootloader** header (`CONFIG_SPI_FLASH_SIZE_OVERRIDE` is off) and
  stops at boot when the header claims more flash than the chip has. `tools/copy-firmware.mjs` therefore writes one
  bootloader per size with the size patched into byte 3 and the appended SHA-256 recomputed, as esptool does for
  `--flash-size`. The flashers then write every image unchanged (`flashSize: 'keep'`, espflash raw segments).
- The partition tables come from `tools/esp-image.mjs`, which writes them as `gen_esp32part.py` does. Each run checks
  it against the build: the 16 MB table and bootloader must come out byte for byte as ESP-IDF built them, every layout
  must fit its chip, and the app must fit the smallest slot (1.5 MB; the app is 0.8 MB at M16, 1.04 MB with WAMR at
  M23, 1.07 MB with the two bundled code drivers at M24 and 1.08 MB after the review pass at M25).
- The module also needs 8 MB of octal PSRAM (`CONFIG_SPIRAM_MODE_OCT`, `R8` modules such as N8R8): without it the
  firmware stops at boot. Quad-PSRAM (`R2`) and PSRAM-less modules are not supported.

File system: **LittleFS** via the `joltwallet/littlefs` component (MIT; to verify in M7 that it builds with IDF 6.0.1 and
that the `littlefs` partition subtype is accepted; fallback: subtype `spiffs` with the same component). Power-loss safe,
which matters because the battery can be pulled at any time.

```
/cfg/<id>.json        stored configurations (id = slug, [a-z0-9-]{1,32})
/cfg/<id>.values.json set values of configuration <id>: {"<node>.<param>": value} (§4.7.1)
/cfg/active           text file: id of the active configuration
/drv/<id>.json        drivers installed at runtime (bundled drivers live in the firmware image, read-only)
/drv/<id>.wasm        the module of an installed code package (M23; written before its manifest, removed after it)
/kv/<id>.json         the store of a code package: {key: base64}, at most 1024 bytes of values (M23)
/sys/settings.json    device settings: name, protection limits, power, Bluetooth mode (§3.8, §6.5)
/sys/hardware.json    the hardware profile ("My vacuum"): {"<type>.<param>": value} (§4.7.1)
/sys/remember.json    values Remember and Timer keep through power-off: {"<config>.<node>": number} (§4.7.1)
```

Rules: every write is atomic (temp file + rename). The built-in `default` configuration and the bundled drivers are
embedded in the app image (`EMBED_TXTFILES`); a stored file with the same id overrides the embedded one (for drivers:
only if its version is higher). NVS is used only by ESP-IDF itself (PHY, BLE).

### 3.7 Boot sequence

1. Reset: all enables have pull-downs, everything is off. IO45 (BRUSH_EN, strapping pin for VDD_SPI) is low through R15.
2. `halInit()`: configure EN pins as outputs driven low (IO45 only now, after strapping), STAT LED on, fault ISR armed.
3. Start `safety` task. Outputs are inhibited until step 9.
4. Boot-loop guard: `halBootCounter` is incremented; it is cleared after 20 s of uptime. If it reaches 3, or if
   **PLUS and MINUS are both held** at this point, enter **safe mode**: do not load any stored configuration, run an
   empty graph, STAT LED blinks the safe-mode code. The link works normally so the app can repair or delete things.
5. Mount `storage` (format on first boot), load `/sys/settings.json`.
6. `3V3_EXT` on, 5 ms, I2C init, INA237: check ID `0x5449`, reset, `ADCRANGE=1`, averaging 16, `SHUNT_CAL=4096`,
   `SOVL` from the protection limit, alert latch on. Read `DIAG_ALRT` once to clear.
7. Register native node types, load bundled drivers, then `/drv/*.json`. A driver that fails to load is skipped with a
   log entry; it never stops the boot.
8. Load `/cfg/<active>.json` → validate → compile. On failure: load the embedded `default`; if that fails too
   (should be impossible, covered by a test): empty graph. The reason is kept as `boot_note` and shown by the app.
9. Start `io`, `control`, `link`; lift the boot inhibit; start BLE. It advertises under the device name (default
   `Caznic-XXXX`, last two MAC bytes) as `ble.mode` allows: `always`; `button` only for 2 minutes after PLUS and MINUS
   were held together for 2 s (with a display the device menu can open on, that chord opens the menu instead, and
   its row *Bluetooth visible* starts the 2 minutes); `off` not at all (and ends a connection).
10. If the wake cause is a button (deep-sleep wake), that button is reported as pressed in the first tick so the
    press that woke the device is not lost.

Time from reset to a running graph: target < 400 ms.

### 3.8 Safety layer (independent of the graph)

The graph can only *ask* services for things. `safety` decides whether power outputs may be on. It has four parts.

**(a) Hard cut, microseconds.** PWR_FLT_N (IO39, wired-OR of INA237 ALERT and the FAULT pins of U16, U17, U62) has a
falling-edge ISR in IRAM that writes MOT_EN and BRUSH_EN low directly through the GPIO register (and detaches IO45 from
any peripheral first). No lock, no log, no I2C in the ISR. `safetyStep()` then does the bookkeeping: reads `DIAG_ALRT`
to find the source, records the fault, puts the motor state machine into `FAULT`.

**(b) Supervised limits, ≤ 20 ms.** Checked in `safetyStep()` from the latest measurements:

| Limit | Default | Setting | Reaction |
|---|---|---|---|
| Over-current peak (hardware, INA237 `SOVL`, every 1 ms conversion compared) | 30 A | `protect.peak_a` (1–35, not below `protect.current_a`; the 25 A fuse carries 140 % far longer than 2 s) | Hard cut via (a), fault `overcurrent` |
| Over-current peak (software, averaged reading, covers the case PWR_FLT_N is already low) | same | same | Immediate cut |
| Over-current (software, averaged reading every 50 ms): above the current limit for longer than the peak time, so a starting motor may draw more for a moment | 20 A for 500 ms | `protect.current_a` (1–24), `protect.peak_ms` (0–2000; 0 = cut at the next reading) | Hard cut, fault `overcurrent` |
| Under-voltage | 3.0 V per cell, cell count auto-detected at boot from the resting voltage (3S–7S) or fixed | `protect.cells`, `protect.cell_min_v` | Soft stop, fault `undervoltage`; latched until voltage recovers by 0.3 V per cell and the run request is released |
| Over-temperature NTC | 80 °C (only if an NTC is connected: reading valid) | `protect.ntc_max_c` | Soft stop, fault `overtemp`, re-enable below limit − 10 K |
| Over-temperature INA237 die / ESP32 chip | 100 °C / 95 °C | fixed | Soft stop |
| Load-switch fault (PWR_FLT_N low, no INA flag) | – | – | Hard cut via (a). If cutting motor and brush released the line, the V_MOT switch was the source (`power_fault`); otherwise the rails are probed one by one to name the source, and the failing rail stays off until `safety.reset` or reboot |
| `control` task stalled > 300 ms | – | – | Hard cut by the esp_timer watchdog; system reset after 2 s |
| INA237 unreachable while the motor runs | 500 ms | – | Soft stop, fault `no_current_sense` (there would be no over-current protection) |

**(c) Sequencing rules**, implemented once in `motor.c` and `rails.c`, not expressible in a graph:

- Motor state machine: `OFF → STARTING → RUNNING → STOPPING → OFF`, plus `FAULT`.
  - `STARTING`: source rail for V_MOT on (see below) → `halMotorEnable(1)` → signal at idle level → wait for the
    LM74502 soft start (300 ms) plus the protocol's arming time (PWM 0 ms, servo 1500 ms at minimum pulse, Xiaomi wake
    byte) → `RUNNING`.
  - `RUNNING`: the target from the graph is slew-limited (node parameters) and handed to the protocol.
  - `STOPPING`: signal to idle; **MOT_EN goes low only when the tacho reads < 50 rpm for 300 ms**, or after a timeout:
    3 s if the tacho never showed a signal during the run, 8 s otherwise. A new run request during `STOPPING` returns
    to `RUNNING` without switching MOT_EN (the switch is never pulsed).
  - A hard cut may switch off immediately (allowed by the hardware rules for emergencies).
  - Minimum off time 500 ms before MOT_EN may go high again.
- Rail dependencies are reference counted in `rails.c`: I2C, INA237 access and the NTC need `3V3_EXT`; the LED strip
  needs `5V_EXT`; V_MOT needs MOT_EN **and** the rail selected by jumper JP60. The firmware cannot read JP60, so the
  motor node has a parameter `logic_level` (`3.3 V` | `5 V`) that tells `rails` which rail to hold. `3V3_EXT` is kept on
  whenever the device is awake (INA237 over-current alert depends on it). `5V_EXT` is on while an LED node exists or
  the motor uses 5 V logic. After `3V3_EXT` is switched on: 5 ms delay, bus reset, INA237 and drivers re-initialised.
- The LED service limits the estimated strip current to 1.0 A (5V_EXT is limited to 1.16–1.34 A): estimate
  `Σ (r+g+b)/765 × 60 mA` per pixel, scale global brightness down if needed. On USB-only power the cap is 0.3 A.
- IO45: configured as output only after boot; never driven before step 2.

**(d) Session rules** (things a connected app can cause):

- **Stop latch**: `safety.stop` (the STOP button, MCP `device_stop`, or all three buttons held 1 s on the device)
  cuts motor and brush with a soft stop and blocks them until `safety.reset`. The latch survives link loss and is
  cleared by reboot. STOP also ends the arm (below), and so does a latched protection fault (a hard cut): after the
  reset the user arms again.
- **Output inhibit during preview**: when a session loads a preview graph (`graph.load`) and has not armed outputs
  (`safety.arm`), motor and brush stay off while everything else runs live. The motor node keeps computing and reports
  what it would do. Standalone operation and stored configurations are never inhibited. The inhibit is tied to the
  session and ends on disconnect by reverting to the stored configuration (see below).
- **The arm ends** (event `safety` `armed` off, telemetry `safety.armed`) when the preview ends, on STOP, on a latched
  protection fault, as soon as the session that controls the preview ends (even while other sessions stay connected;
  until a controlling session is back the preview's actuators are held and `safety.arm` has no effect), and when a new
  preview adds a node that moves or commands that the running graph did not have under the same id and type (a motor, a
  brush, a driver `actuator`, a driver that `commands` and is no display).
- **No start by itself after a block**: motor and brush run only once their run request was seen off after the last
  block ended – a fault, the stop latch, or an inhibit (an unarmed preview lifted by Apply or `safety.arm`, the
  device menu). A trigger held, or a toggle left on, through the block waits for its release, like after an
  under-voltage stop. The boot inhibit ends before the first control tick, so the press that wakes the device still
  starts the motor (§3.7).
- **Virtual button presses and overrides** expire: each needs a refresh within 1 s (the app refreshes every 300 ms
  while the pointer is down); all are cleared when the link drops.
- **Link loss with an unsaved preview**: the preview keeps running for 10 s (BLE hiccup tolerance), then the device
  reverts to the stored active configuration. A preview never survives without its app. Event `cfg.reverted`.

**Actuators held** (proposal §2.5): a driver of category `actuator` (servos, relays, pumps on I2C, SPI or the J40 UART)
is held whenever the motor and brush are: STOP, a protection fault, the boot, an unarmed preview, the device menu, a
preview without its controlling app, and before sleep or a reset (the link asks for it, then waits up to 200 ms).
Holding sends the driver's safe bytes once, within one io cycle, and from then on refuses every op that sends; reads go
on, so a sensor part keeps its outputs live, and a poll that would send makes the node quiet with invalid outputs. The
node reports `disarmed`; on release it starts again with `init` and a `write` of the current inputs. This is best
effort at io priority, not the hard cut of (a): the module must obey its safe bytes, and the current limits do not see
a module with its own supply. An actuator installs only if its test vectors, including the safe bytes, pass (§5.3).

**Hardware resource ownership**: every node type declares the resources it needs; `compile` refuses a graph in which
two nodes claim the same one (§4.5). Services additionally assert a single owner at runtime.

**Invalid graph**: a graph that fails validation is never activated; the running one continues. At boot see §3.7 step 8.

**Sensor disappears**: three consecutive failed polls → node state `missing`, outputs invalid, re-probe every 1 s,
`init` runs again when it answers. What an invalid value means downstream is defined by the consumer (§4.3): the
motor stops, LEDs go dark, a display shows `--`. A `fallback` node makes a different choice explicit.

**STAT LED** (when no node owns it): on = running, slow blink = safe mode, two short blinks = fault, off = sleep.

### 3.9 Power management

There is no hard power switch; the board runs whenever a battery is connected. `settings.power.sleep_after_min`
(default 10, 0 = never): if the motor has been off, no button was pressed and no link was active for that time, the
device switches all rails off, puts the INA237 into shutdown and enters deep sleep with ext1 wake (any of IO14/15/21
low). Waking is a normal boot (§3.7 step 10).

### 3.10 Motor protocols

`motor_proto.h` is the extension point for "other protocols later":

```c
typedef struct {
  const char * id;                                  // "pwm", "servo", "xiaomi"
  bool ( *start )( const motor_cfg_t * t_cfg );     // configure signal pins, output idle level
  void ( *set )( float t_level );                   // 0..100 %, called every tick while RUNNING
  void ( *idle )( void );                           // stop level, keep the signal alive
  void ( *stop )( void );                           // release the pins
  void ( *step )( uint32_t t_nowMs );               // periodic work (UART frames, RX parsing)
  uint32_t armMs;                                   // time at idle before the first non-zero level
  bool ( *telemetry )( motor_telemetry_t * t_out ); // optional: rpm / error from the ESC, else NULL
} motor_proto_t;
```

| Protocol | Signal | Parameters | State |
|---|---|---|---|
| `pwm` | LEDC on IO17, default 1 kHz | `freq_hz` 50–20 000, `duty_min` %, `duty_max` %, `invert` | Works on the board in the test suite |
| `servo` | LEDC, 50–400 Hz, pulse width | `rate_hz`, `pulse_min_us` 1000, `pulse_max_us` 2000 | Signal generation proven in the test suite |
| `xiaomi` | UART2 9600 8E1, TX IO17, RX IO18 **inverted in the HAL** (set before the pin is attached) | `eco_below` and `boost_above` map 0–100 % to eco / mid / boost; no ramp (the mode changes at once) | **Experimental.** Frames, sequence and gaps on the wire as in the V1 firmware, which ran the ESC (V1 timed each gap from the end of the previous frame, so its constants of 25 / 50 ms are about 39 / 59 ms start to start): wake `FE` when the soft start is over (`armMs` 0), the first CTRL 30 ms later; then CTRL `AC 03 07 <mode> 55 <run?2:0> 00 02 00 00 00 <sum>`, at least 40 ms later SETP `AC 01 03 <run?mode:0> <speed_hi> <speed_lo> 00 <sum>`, at least 60 ms later the next CTRL (100 ms cycle; gaps are minimums on the 10 ms tick); sum = byte sum of bytes 1..n−2. Stop: CTRL with the run bit off at once (mode byte = last running mode), SETP stop 30 ms later, three such pairs with 75 ms from each SETP to the next CTRL, done after 250 ms. Replies are counted, not used: the log shows the first reply frame and how many bytes, well-formed frames and copies of our own frames came back. V1 switched the ESC's supply together with the frames; a powered ESC receiving the wake byte, the stop sequence and a resume are new here. It did not run the motor on V2 yet (risk R3); the V2 test suite sent the same running frames with other timing. Bench suspect first: R606 (10 kΩ in series with TX after the level shifter U63, with a 100 kΩ pull-down) and JP60; see `HARDWARE-SMOKE-TEST.md` §15. Built in M15 (frames and timing checked tick by tick in `test_motor`), hidden behind Expert mode until confirmed. |

Adding a protocol = one file implementing `motor_proto_t` + one line in the protocol table + an option in the motor
node's `protocol` parameter.

### 3.11 Code conventions (firmware)

- C11, warnings as errors. House style as in the existing V2 firmware: functions `moduleVerbNoun()` (`motorStep`,
  `graphCompile`), types `snake_case_t`, parameters `t_name`, file statics `m_name`, constants `kName`, one module =
  one `.c` + one `.h` with a header comment that states the module's job in two lines. `.clang-format` enforces layout.
- Functions do one thing; guideline ≤ 40 lines. No function has more than one level of callback indirection.
- Every public function returns `err_t` or a value, never both through globals. Errors carry a code and an optional
  detail list (`err.h`) that reaches the user unchanged (§6.4).
- No dynamic allocation after a graph is running except in `link` (JSON) and on graph load.
- All comments and identifiers in English. Comments explain why, and state units.

---

## 4. Node graph model

### 4.1 Port types

Four types. Fewer types mean fewer dead ends when wiring.

| Type | Storage | Wire colour (§9.3) | Notes |
|---|---|---|---|
| `num` | float32 | ink | Carries a `unit` and a nominal `range` in the descriptor (display and mapping hints only; values are not clamped by the type). |
| `bool` | bool | blue | A port may be flagged `pulse`: true for exactly one tick (button `pressed`, `edge` outputs). A pulse is still a `bool`; the flag only changes how the UI draws it. There is no separate event type. |
| `color` | RGB888 | magenta | |
| `text` | pointer to a node-owned buffer, ≤ 32 bytes of UTF-8 up to U+017F (Latin-1, Latin Extended-A) | green | For displays. |

Every value has a **valid** flag. Invalid means "no trustworthy value right now" (sensor missing, stale, out of range).

Implicit conversions on a link (everything else is a validation error):

| From → To | Rule |
|---|---|
| `bool` → `num` | false = 0, true = 1 |
| `num` → `bool` | true if ≥ 0.5 |
| `num` → `text` | formatted with the source port's `decimals` and `unit` (`23.5 °C`) |
| `bool` → `text` | `ON` / `OFF` |

Invalid stays invalid through a conversion; as text it renders `--`.

### 4.2 Units and ranges

- **Control levels are percent, 0–100** (`unit: "%"`): motor speed, LED level, brightness. Chosen over 0–1 because
  users type and read these numbers.
- Physical values use SI-style units from a fixed list: `V`, `A`, `W`, `°C`, `rpm`, `mm`, `lx`, `hPa`, `g`, `°/s`,
  `µT`, `°`, `s`, `ms`, `h`, `Hz`, `%`, `1/s`, `steps`, `ppm` (gas concentration), or none.
- Links never rescale. When the user connects an output whose range differs from the input's range (e.g. `0–1023` →
  `0–100 %`), the editor offers **Insert Map Range**, pre-filled from both port ranges, as a one-click action on the wire.

### 4.3 Evaluation semantics

- **Tick.** Fixed 100 Hz. Each tick: (1) snapshot the latest samples of all input nodes, (2) evaluate all nodes once
  in topological order, (3) hand targets to services. A node reads its inputs from value slots written earlier in the
  same tick, so a signal crosses any number of nodes within one tick.
- **Order.** Computed at compile time (Kahn's algorithm, ties broken by node id for determinism).
- **Cycles** are rejected unless every cycle passes through a unit delay: `previous` or `remember`, the node types whose
  descriptor says `"breaks_loops": true` (the firmware's `post` hook). A delay outputs last tick's input and is ordered
  as a source, which breaks the cycle. This is the only way to build feedback.
- **Unconnected inputs** use the port's default, which for most ports is editable as a parameter of the same name
  (shown inline on the node, like Blender's socket fields).
- **One link per input, any number per output.**
- **Invalid inputs.** Default behaviour of a logic node: if any connected input it needs is invalid, its outputs are
  invalid. Exceptions are stated in the catalog (`fallback`, `select`, `logic`, stateful nodes keep their state).
  Output nodes map invalid to their safe state: motor → stop request, brush → off, LED strip → pixels of this node
  off, display → `--`, driver outputs → the driver's `safe` values.
- **Stale samples** (§3.4) are invalid.
- **Time** inside nodes comes from the tick counter (10 ms steps), not from a clock, so behaviour is deterministic and
  testable; the simulator and the tests advance virtual time.
- **Hot swap.** A new graph is compiled next to the running one and swapped between two ticks. Within one
  configuration (the same id, or the id a rename gave it) state is carried over for every node whose id, type and type
  revision are unchanged (a toggle stays toggled, a counter keeps its value); driver instances with unchanged driver,
  address and parameters are not re-initialised; the motor keeps running if the same motor node still requests it.
  Another configuration, `cfg.activate` and a revert (a preview left without Apply) start every node fresh, so nothing
  of a dropped preview or of another configuration carries over. After an Apply that lifted the preview inhibit,
  motor and brush wait for their run request to go off once (§3.8). Changing a single parameter uses `graph.param`
  and does not recompile unless the node type marks the parameter as structural (`rebuild: true`, e.g. LED count, I2C
  address).
- **Overrides** (test controls): any port can be forced to a value for a limited time. An overridden output port
  replaces the node's result; an overridden input port replaces its link. Overrides are session state, never stored.

### 4.4 Node type interface (native)

```c
typedef struct {
  const char *        type;        // "map_range"
  uint8_t             rev;         // bump when state layout or semantics change
  const char *        descriptor;  // JSON: name, category, summary, inputs, outputs, params, resources, hints
  uint16_t            stateSize;   // bytes of per-instance state
  err_t ( *init )( node_ctx_t * t_n );                    // parse params into state, claim services; may be NULL
  void  ( *tick )( node_ctx_t * t_n );                    // read inputs, write outputs; must not block
  err_t ( *param )( node_ctx_t * t_n, const char * t_id );// a parameter changed live; may be NULL
  void  ( *deinit )( node_ctx_t * t_n );                  // release services; may be NULL
} node_type_t;
```

Helpers used inside `tick`: `inNum(n, i)`, `inBool`, `inColor`, `inText`, `inValid(n, i)`, `outNum(n, i, v)`,
`outBool`, `outColor`, `outText`, `outInvalid(n, i)`, `paramNum(n, "id")`, `tickMs(n)`. The descriptor is a JSON
string literal next to the code so that one file fully describes a node type; `catalog.c` parses it once at boot and
checks it against the same rules as driver-generated descriptors.

**Adding a native node type** = one file in `nodes/` + one line `NODE( map_range )` in `nodes/node_list.def`.

### 4.5 Node catalog

Categories as shown in the palette: **Inputs**, **Outputs**, **Devices** (drivers, Qwiic and J40, §5), **Logic**, **Math**,
**Time**, **Color & Text**, **Constants**. `D` = default. Parameters marked **S** are pinned to the Settings tab by
default when the node is added. Nodes marked **E** appear only in Expert mode. Every descriptor lists `search` words,
English and German ("wenn", "merken", "blinken"), that the block search finds it by (M19). docs/NODES.md is the
generated full list.

#### Inputs (on-board)

| Type · Name | Outputs | Parameters | Behaviour · Resource |
|---|---|---|---|
| `button` · Button | `down` bool · `pressed` pulse · `released` pulse · `click` pulse · `long` pulse | `button` trig \| plus \| minus (D trig) · `long_ms` 600 | Debounced 20 ms, OR-ed with the virtual button from the app. `click` fires on release before `long_ms`; `long` fires once when held `long_ms`. While PLUS and MINUS are held for the device menu they fire no `long`, and a press the menu takes over ends without `click`, `long` or `released`. Resource `btn:<button>`. |
| `battery` · Battery | `voltage` V · `current` A · `power` W · `percent` % · `on_battery` bool | – | INA237 at 20 Hz. Current is motor + brush only (hardware). `percent` is the battery service's charge estimate, the same the app shows (`sys` frame `bat.soc`): the INA237 has no charge counter, so it is read from the resting voltage per cell on a Li-ion curve, with `protect.cell_min_v` as 0 % and the cell count from `protect.cells` (else detected at rest); low-pass 5 s, held while current > 2 A and for 3 s after (rev 2; rev 1 had its own `cells`, `cell_empty_v`, `cell_full_v`). `on_battery` false when voltage < 2 V (USB only); then `voltage`, `percent` invalid. Resource `battery`. |
| `ntc` · Temperature probe | `temperature` °C | `r25_ohm` 10000 · `beta` 3950 | External NTC on J53. Invalid when open or shorted. Resource `ntc`. |
| `chip_temp` · Board temperature | `temperature` °C | – | ESP32 internal sensor. |
| `device` · Device status | `fault` bool · `linked` bool · `uptime` s · `start` pulse | – | `fault`: a protection is active. `linked`: an app is connected. `start`: one pulse after switching on and after another configuration starts (as the Start block). |
| `ctl_switch` · Dashboard switch | `on` bool | `value` false **S** | An on/off switch on the dashboard, in Settings and in the device menu (M19). Its value is a setting: changing it is a set value (§4.7.1). |
| `ctl_slider` · Dashboard slider | `value` num | `value` 50 **S** · `min` 0 · `max` 100 · `step` 1 · `unit` "%" | A slider; `value` takes its range, step and unit from the other parameters (`range_from`), in the app and the device menu. |
| `ctl_choice` · Dashboard choice | `index` num · `text` text | `value` 0 **S** · `options` "Eco, Normal, Turbo" | Up to eight options; `value` picks one (`labels_from`: the app and the menu show the option names). |
| `ctl_button` · Dashboard button | `down` bool · `pressed` pulse | – | Input `press` (**E**): the dashboard holds it on while the button is pressed (`live.control_down`), or it is wired. |

The motor's tacho is an output port of the `motor` node (one physical resource, one node).

#### Outputs (on-board)

| Type · Name | Inputs (default) | Outputs | Parameters | Behaviour · Resource |
|---|---|---|---|---|
| `motor` · Motor | `speed` % (0) · `enable` bool (true) | `rpm` rpm · `running` bool · `level` % | `protocol` pwm \| servo \| xiaomi(E) · `logic_level` 3.3 V \| 5 V (D 3.3 V; must match jumper JP60) · `max_speed` % 100 **S** · `ramp_up_s` 0.5 **S** · `ramp_down_s` 0.3 · `tacho_ppr` 2 · pwm: `freq_hz` 1000, `duty_min` 0, `duty_max` 100, `invert` false · servo: `rate_hz` 50, `pulse_min_us` 1000, `pulse_max_us` 2000 · xiaomi: `eco_below` 34, `boost_above` 67 | Run request = `enable` and `speed` > 0.5 (both valid). Target = `min(speed, max_speed)`, slew-limited, mapped to the protocol range. Start, coast-down and switch-off are done by the motor service (§3.8c). `level` is the level actually output; `rpm` is invalid without a tacho signal. Resource `motor`. |
| `brush` · Brush | `on` bool (false) | – | – | On/off only (the hardware switch is slow; PWM is not offered). Follows safety like the motor. Resource `brush`. |
| `led_strip` · LED strip | `level` % (100) · `color` color (param) · `on` bool (true) | – | `first` 0 · `count` 10 (a hardware value of "My vacuum", §4.7.1) · `effect` bar \| solid \| dot (D bar) · `color` #FF5A00 · `background` #000000 · `brightness` % 30 **S** · `reverse` false | `bar`: fills `level` of the pixel range, last pixel dimmed proportionally. `solid`: all pixels, `level` scales brightness. `dot`: one pixel at `level`. Several nodes may drive one strip if their ranges do not overlap. Resource `led:<first>..<first+count-1>`. Total ≤ 256 pixels. |
| `status_led` · Status LED | `on` bool (false) | – | `blink_hz` 0 | Takes the STAT LED from the system blink codes. Resource `statled`. |

#### Devices (Qwiic and J40)

One node type per driver, `drv:<id>`. Ports and parameters come from the driver file (§5). Every driver node has the
instance parameters `addr` (one of the driver's addresses) and `mux_ch` (none, 0–3). Display drivers get the standard
display ports and up to four screens (M18, proposal §3; DRIVERS.md "Displays"): per screen four text slots and a bar
(screen 1 `line1`…`line4`, `bar`; screens 2–4 `s<n>_1`…`s<n>_4`, `s<n>_bar`), `show` (1–4) and `on` bool (true);
parameters `screen1`…`screen4` (the screen type), `labels<n>`, `icon<n>`, `decimals` and `text_size` 1 | 2. A slot
input is shown only while its screen's type uses it (port `show_if`) and named by that type (port `names`).
Resource `i2c:<mux_ch>:<addr>`.

#### Logic

| Type · Name | Inputs (default) | Outputs | Parameters | Behaviour |
|---|---|---|---|---|
| `compare` · Compare | `a` num · `b` num (param) | `out` bool | `op` < \| ≤ \| > \| ≥ \| = \| ≠ (D >) · `b` 0 **S** · `hysteresis` 0 | With hysteresis `h`, the output changes only when `a` crosses `b ± h/2`. `=` uses a tolerance of `max(h, 1e-6)`. |
| `logic` · Logic | `a` … `h` bool, one collecting input *Inputs* | `out` bool | `op` and \| or \| xor \| nand \| nor (D and) | Only connected inputs take part. An invalid input counts as false. |
| `not` · Not | `in` bool | `out` bool | – | |
| `gate` · Gate | `in` num · `open` bool (true) | `out` num | `closed_value` 0 | Passes `in` while `open`, else outputs `closed_value`. Invalid `open` counts as closed. |
| `select` · Switch | `cond` bool · `a` num (param) · `b` num (param) | `out` num | `a` 100 · `b` 0 | `cond ? a : b`. Only the selected input must be valid. |
| `toggle` · Toggle | `trigger` bool · `set` bool · `reset` bool | `state` bool | `start` false | Flips on each rising edge of `trigger`. `set` / `reset` force the state (reset wins). This is the "motor enable flipped by a button press" node. |
| `edge` · Edge | `in` bool | `rise` pulse · `fall` pulse · `change` pulse | – | |
| `counter` · Counter | `up` bool · `down` bool · `reset` bool | `value` num | `min` 0 · `max` 100 · `step` 10 **S** · `start` 0 · `wrap` false | Steps on rising edges. |
| `levels` · Levels | `up` bool · `down` bool · `reset` bool · `set` num | `value` num · `index` num | `levels` [30, 60, 100] **S** (1–8 numbers) · `start` 0 (index) · `wrap` false | Steps through a list of values on rising edges; the PLUS/MINUS speed-stage node. A connected `set` jumps to that stage whenever its rounded value changes (Remember → `set` starts at the last stage). |
| `if_num` · If / else if | `c1`…`c4` bool · `v1`…`v4` num (param) · `else` num (param) | `out` num · `which` num (**E**) | `count` 1–4 (D 2) · `v1`…`v4` · `else` 0 | The first condition that is on gives its value, else `else`. Only the chosen value must be valid. |
| `choose_num` · Choose by number | `index` num · `v0`…`v7` num (param) | `out` num | `count` 2–8 (D 3) · `v0`…`v7` | The rounded index, limited to the values in use, picks a value; an invalid index gives invalid. |
| `in_range` · In range | `value` num · `min` · `max` num (param) | `in` bool | `min` 10 · `max` 45 · `hysteresis` 0 (**E**) | On while `min ≤ value ≤ max`; with hysteresis it turns on `h/2` inside and off `h/2` outside. |
| `changed` · Changed | `value` num | `changed` pulse · `last` num (**E**) | `step` 1 | A pulse when the value moved at least `step` from the last pulse (0: any change), and when it becomes valid. |
| `remember` · Remember | `in` num | `out` num | `start` 0 | Keeps the last valid input through power-off (§4.7.1), one tick later like Previous value, so it may close a loop without one. |
| `hold` · Sample & hold | `in` num · `hold` bool | `out` num | – | Follows `in`; freezes while `hold` is true. |
| `fallback` · Fallback | `in` num | `out` num · `valid` bool | `value` 0 | Outputs `in` when valid, otherwise `value`. `out` is always valid. |
| `previous` · Previous value | `in` num | `out` num | `start` 0 | Last tick's input. A feedback loop needs it or a Remember. **E** |

#### Math

| Type · Name | Inputs (default) | Outputs | Parameters | Behaviour |
|---|---|---|---|---|
| `map_range` · Map range | `in` num | `out` num | `in_min` 0 · `in_max` 100 · `out_min` 0 · `out_max` 100 · `clamp` true · `curve` linear \| ease \| exponential | Linear rescale; `in_min` may be greater than `in_max` (inverts). |
| `math` · Math | `a` num · `b` num (param) | `out` num | `op` add \| subtract \| multiply \| divide \| min \| max \| average \| power \| modulo \| abs (D add) · `b` 0 | Division by zero gives invalid. |
| `aggregate` · Sum / Min / Max | `v1` … `v8` num, one collecting input *Values* | `out` num | `op` sum \| min \| max \| average (D sum) | Only connected inputs with a valid value count; with none the result is invalid. |
| `clamp` · Clamp | `in` num | `out` num | `min` 0 · `max` 100 **S** | |
| `smooth` · Smooth | `in` num | `out` num | `time_ms` 200 | First-order low-pass. Holds its last value for up to 500 ms of invalid input, then becomes invalid. |
| `ramp` · Ramp | `in` num | `out` num | `up_per_s` 100 · `down_per_s` 100 | Slew-rate limit. |
| `deadband` · Deadband | `in` num | `out` num | `width` 1 | Output changes only when the input moved more than `width` from the last output (noisy sliders). |
| `accumulate` · Accumulate | `in` num · `reset` bool | `value` num | `gain` 1 · `min` 0 · `max` 100 · `start` 0 **S** | Adds `gain ×` each change of `in` to `value`, clamped. Turns an endless encoder position into a bounded level without a dead zone. |
| `expression` · Expression | `a` `b` `c` `d` num | `out` num | `expr` "a" | Formula in the driver expression language (§5.5) over the inputs. **E** |
| `pid` · PID | `setpoint` num (param) · `measured` num · `enable` bool (true) | `out` num · `error` num | `kp` 1 · `ki` 0 · `kd` 0 · `out_min` 0 · `out_max` 100 · `off_value` 0 · `reverse` false | Derivative on the measurement, anti-windup that stops the integral where the output reaches a limit; off or invalid gives `off_value` and clears the integral. **E** |
| `rate` · Rate of change | `value` num | `rate` num/s | `smooth` 0.2 s | Change per second, smoothed. **E** |
| `peak` · Peak hold | `value` num · `reset` bool | `peak` num | `mode` max \| min | Highest (lowest) value since the last rising `reset`. **E** |

#### Time

| Type · Name | Inputs | Outputs | Parameters | Behaviour |
|---|---|---|---|---|
| `delay` · Delay | `in` bool | `out` bool | `on_ms` 0 · `off_ms` 0 **S** | Output turns on after `in` was true for `on_ms`, off after false for `off_ms` (run-on time for the brush). |
| `pulse` · Timer pulse | `trigger` bool | `out` bool · `remaining` s | `duration_ms` 1000 **S** · `retrigger` true | True for `duration_ms` after a rising edge. |
| `oscillator` · Oscillator | – | `out` num · `square` bool | `wave` sine \| triangle \| saw \| square · `period_s` 1 · `min` 0 · `max` 100 | Free running; for breathing and blinking. |
| `timer` · Timer | `run` bool · `reset` bool | `run_s` s · `total_s` s · `total_h` h · `running` bool (**E**) | `keep` true | Counts while `run` is on: this run (held after it stops) and the total since the last reset. With `keep` the total survives power-off (kept every full minute, when a run stops and on reset). |
| `sequence` · Sequence | `start` bool · `stop` bool | `value` num · `running` bool · `step` num (**E**) · `done` pulse | `count` 1–8 · `loop` false · `idle` 0 · `v1`/`t1` … `v8`/`t8` | A rising `start` runs the steps from 1, each value for its time; `stop` ends it; `done` after the last step (not with `loop`). |

#### Color & Text

| Type · Name | Inputs (default) | Outputs | Parameters | Behaviour |
|---|---|---|---|---|
| `gradient` · Gradient | `t` % | `color` color | `from` #00C853 · `mid` (none) · `to` #FF1744 | Interpolates in RGB between 2 or 3 stops. |
| `hsv` · HSV color | `hue` ° (0) · `saturation` % (100) · `value` % (100) | `color` color | – | |
| `select_color` · Color switch | `cond` bool · `a` color (param) · `b` color (param) | `color` color | `a` #FF5A00 · `b` #000000 | |
| `format` · Format text | `value` num | `text` text | `template` "{}" · `decimals` 0 | `{}` is replaced by the value; e.g. `{} rpm`. Invalid renders `--`. |
| `select_text` · Text switch | `cond` bool | `text` text | `a` "ON" · `b` "OFF" | |
| `if_color` · `if_text` | as `if_num`, with colors or texts | `color` / `text` · `which` | as `if_num` | |
| `choose_color` · `choose_text` | as `choose_num`, with colors or texts | `color` / `text` | as `choose_num` | |

#### Constants

| Type · Name | Outputs | Parameters |
|---|---|---|
| `const_num` · Number | `out` num | `value` 0 **S** · `unit` (label only) |
| `const_bool` · On/Off | `out` bool | `value` false **S** |
| `const_color` · Color | `out` color | `value` #FF5A00 **S** |
| `const_text` · Text | `out` text | `value` "" **S** |
| `start` · Start | `start` pulse | – (one pulse after switching on and after another configuration loads; edits of the running one give none) |

**Parameter types** (shared by native nodes and drivers): `num` (`min`, `max`, `step`, `unit`), `bool`, `enum`
(`options: [{v, label}]`), `color`, `text` (≤ 32 chars), `num_list` (1–8 numbers), `addr` (I2C address from the driver's
list), `expr`. Each may carry `info` (the text of its "i" bubble), `setting` (pinned by default), `expert`,
`rebuild` (structural), `show_if` (`{"param": "protocol", "is": "pwm"}`; hides irrelevant fields). Ports may carry
`expert` too (§9.8), and inputs `group`: 2–8 consecutive inputs of one type with the same group name form a
*collecting input*, drawn as one pill that takes a wire per input (Logic's *Inputs*, Sum / Min / Max's *Values*).
A node type that may close a feedback loop says `"breaks_loops": true`.

### 4.6 Resource and validation rules

Validation runs in two places with the same rule ids. The **app** validates while editing (instant feedback, no round
trip); the **device** validates everything again on `graph.load` and is authoritative. A shared test corpus
(`sim/tests/corpus/*.json` with expected rule ids) is run against both implementations.

| Rule id | Rule |
|---|---|
| `format` | `caznic` version supported; document ≤ 32 kB; required keys present; ids match `[a-z][a-z0-9_]{0,15}` and are unique |
| `limits` | ≤ 64 nodes, ≤ 160 links, ≤ 8 driver nodes, LED pixels ≤ 256 |
| `unknown_type` | Node type exists in the device catalog (for `drv:*`: driver installed) |
| `param` | Every parameter known, of the right type and within its range; enum value exists |
| `port` | Link endpoints exist; direction output → input |
| `type` | Types equal or implicitly convertible (§4.1) |
| `fan_in` | At most one link per input port |
| `cycle` | No cycle without a `previous` or `remember` node (a type with `breaks_loops`) |
| `resource` | No resource claimed twice: one `motor`, one `brush`, one node per button, LED ranges disjoint, I2C `(mux_ch, addr)` unique, never `0x45` (INA237) nor the mux address |
| `i2c_mux` | `mux_ch` set only if the configuration declares a mux (`i2c.mux`) |
| `expr` | Expressions compile; only known identifiers |
| `setting` | Every pinned setting refers to an existing node and parameter |

Warnings (do not block): `unused_output` node without outgoing links that has no side effect, `no_motor`,
`motor_always_on` (motor `enable` unconnected and `speed` fed by a constant), `rail_budget` (estimated 3V3_EXT load of
the selected drivers > 250 mA; each driver declares `current_ma`).

A validation result is a list of `{rule, severity, node?, port?, param?, msg}`; the editor marks the node and lists
all entries in the problems bar.

### 4.7 Configuration format

```jsonc
{
  "caznic": 1,                       // format version (integer)
  "id": "default",                   // file name on the device, [a-z0-9-]{1,32}
  "name": "Default",                 // shown in the UI, ≤ 40 chars
  "note": "",                        // optional, ≤ 200 chars, shown in the configuration list
  "i2c": { "speed": 400000, "mux": null },   // optional; mux = address of a PCA9546 or null
  "nodes": [
    { "id": "speed", "type": "levels",
      "params": { "levels": [30, 60, 100] }, // only values that differ from the default
      "ui": { "x": 300, "y": 280, "label": "Speed" } }  // ui is ignored by the firmware
  ],
  "links": [ ["plus.click", "speed.up"] ], // ["<node>.<output port>", "<node>.<input port>"]
  "settings": [ { "node": "speed", "param": "levels", "label": "Speed levels" } ]  // pinned to the Settings tab, in order
}
```

**Versioning and migration.**

- Within format version 1, changes are additive: unknown keys are ignored, missing parameters take defaults.
- A node type whose semantics must change gets a new type id (`map_range2`); the old one stays for at least one major
  firmware version. Therefore the firmware needs no migration code and stored configurations keep working after an
  update, also standalone.
- A new format version (`caznic: 2`) is only introduced for structural changes. The firmware then keeps reading
  version N−1; the app migrates stored configurations on connect (`model/migrate.ts`, one pure function per step, with
  fixtures) and writes them back after the user confirms.
- The firmware reports `cfg_formats: [1]` in `hello`; the app refuses to send anything else.

#### 4.7.1 Values outside the document: set values and the hardware profile (M17, proposal §5)

A parameter runs with the first of these that applies (`graph/layers.c`, used by `compile.c` and `validate.c`):

1. **A set value** (`/cfg/<id>.values.json`, keyed `"<node>.<param>"`): what a person changed while using the vacuum,
   in Settings, on the dashboard or (M18) in the device menu. Only for parameters the configuration pins in
   `settings` and that change live: no `rebuild`, no `hardware`, no `expr`. A set value runs only where the running
   graph pins its parameter, and one that does not fit the parameter is ignored. It never changes the document (I7)
   and takes effect at once; the file is written about 1 s after the last change (at the latest 10 s after the first),
   and at once before sleep, a restart, and switching, renaming or deleting the configuration. A preview runs with
   the set values of the active configuration; a setting only the preview pins is refused until Apply. Apply
   (`cfg.write`, `cfg.save`) keeps those that still fit, removes those equal to the stored value ("Use as default")
   and reports the rest as `dropped`; renaming a configuration takes them along, deleting it deletes them, a
   configuration saved as a new one starts with them.
2. **The document's value.**
3. **The hardware profile** (`/sys/hardware.json`, keyed `"<type>.<param>"`): facts about the vacuum for parameters
   with `"hardware": true` in the descriptor (motor signal and its timing, LED count, NTC values). The same for every
   configuration, so switching configurations cannot change the motor type.
4. **The descriptor's default.**

Migration: when a configuration is stored (`cfg.write`, `cfg.save`) or activated, each hardware value in it moves into
the profile if the profile has none for that parameter, and is removed from the document if it equals the profile.
A differing value stays as that configuration's override (the app reports it as a warning, rule
`hardware_override`). The built-in default configuration carries no hardware values. Commands: `values.*`, `hw.*`
(PROTOCOL.md "Settings").

**Kept values (M19).** *Remember* and *Timer* keep a number through power-off in `/sys/remember.json`, keyed
`"<config>.<node>"` (at most 32, `services/remember.c`), so each configuration keeps its own. They are not parameters
and never touch the document. The link task writes changes at most every 10 s, and at once before deep sleep and a
restart; a failed write is tried again 10 s later; a factory reset writes nothing back. A power cut loses at most the
last 10 s. Renaming a configuration takes its kept values along (its nodes go on, `nodeNewConfig`), deleting it
deletes them. Storing or activating a configuration drops the values of nodes it no longer has as Remember or Timer
with Keep, and the values of previews that were never stored once they end. A Timer keeps its total when it stops
running, also when its node leaves. When all places are used, a node that cannot keep its value reports the error
`full`.

### 4.8 Default configuration (`configs/default.json`, built into the firmware)

PWM motor; PLUS / MINUS step the target speed; holding TRIG runs motor and brush; the LED strip shows the target speed.

```json
{
  "caznic": 1, "id": "default", "name": "Default",
  "nodes": [
    { "id": "trig",  "type": "button", "params": { "button": "trig" },  "ui": { "x": 40,  "y": 60  } },
    { "id": "plus",  "type": "button", "params": { "button": "plus" },  "ui": { "x": 40,  "y": 240 } },
    { "id": "minus", "type": "button", "params": { "button": "minus" }, "ui": { "x": 40,  "y": 420 } },
    { "id": "speed", "type": "levels", "params": { "levels": [30, 60, 100] }, "ui": { "x": 320, "y": 300, "label": "Speed" } },
    { "id": "motor", "type": "motor",  "ui": { "x": 620, "y": 60 } },
    { "id": "brush", "type": "brush",  "ui": { "x": 620, "y": 300 } },
    { "id": "leds",  "type": "led_strip", "params": { "effect": "bar" }, "ui": { "x": 620, "y": 420 } }
  ],
  "links": [
    ["plus.click", "speed.up"], ["minus.click", "speed.down"],
    ["speed.value", "motor.speed"], ["trig.down", "motor.enable"],
    ["trig.down", "brush.on"], ["speed.value", "leds.level"]
  ],
  "settings": [
    { "node": "speed", "param": "levels", "label": "Speed levels" },
    { "node": "motor", "param": "max_speed", "label": "Maximum speed" },
    { "node": "motor", "param": "ramp_up_s", "label": "Start ramp" },
    { "node": "leds",  "param": "brightness", "label": "LED brightness" }
  ]
}
```

### 4.9 Example "Laser Input" (`configs/laser-input.json`)

A VL6180X distance sensor sets the speed: the closer the hand, the faster. TRIG toggles the motor. Nothing in range
(sensor output invalid) falls back to 0 %.

```json
{
  "caznic": 1, "id": "laser-input", "name": "Laser Input",
  "nodes": [
    { "id": "trig",   "type": "button", "params": { "button": "trig" }, "ui": { "x": 40, "y": 60 } },
    { "id": "run",    "type": "toggle", "ui": { "x": 320, "y": 60 } },
    { "id": "laser",  "type": "drv:vl6180x", "params": { "addr": "0x29" }, "ui": { "x": 40, "y": 260 } },
    { "id": "map",    "type": "map_range", "params": { "in_min": 180, "in_max": 30, "out_min": 0, "out_max": 100 }, "ui": { "x": 320, "y": 260 } },
    { "id": "idle",   "type": "fallback", "params": { "value": 0 }, "ui": { "x": 560, "y": 260 } },
    { "id": "smooth", "type": "smooth", "params": { "time_ms": 200 }, "ui": { "x": 780, "y": 260 } },
    { "id": "motor",  "type": "motor", "ui": { "x": 1020, "y": 60 } },
    { "id": "leds",   "type": "led_strip", "ui": { "x": 1020, "y": 320 } }
  ],
  "links": [
    ["trig.pressed", "run.trigger"], ["run.state", "motor.enable"],
    ["laser.distance", "map.in"], ["map.out", "idle.in"], ["idle.out", "smooth.in"],
    ["smooth.out", "motor.speed"], ["smooth.out", "leds.level"]
  ],
  "settings": [
    { "node": "map", "param": "in_min", "label": "Far distance (stop)" },
    { "node": "map", "param": "in_max", "label": "Near distance (full speed)" },
    { "node": "motor", "param": "max_speed", "label": "Maximum speed" }
  ]
}
```

### 4.10 Example "Encoder and Temperature Sensor" (`configs/encoder-and-temperature.json`)

The rotary encoder sets the speed, its push button toggles start, and the motor only runs while the SHT40 reads below
35 °C. The LEDs and the encoder's own pixel turn red when it is too warm.

```json
{
  "caznic": 1, "id": "encoder-and-temperature", "name": "Encoder and Temperature Sensor",
  "nodes": [
    { "id": "enc",   "type": "drv:seesaw_encoder", "params": { "addr": "0x36" }, "ui": { "x": 40, "y": 60 } },
    { "id": "temp",  "type": "drv:sht40", "params": { "addr": "0x44" }, "ui": { "x": 40, "y": 320 } },
    { "id": "speed", "type": "accumulate", "params": { "gain": 5, "min": 0, "max": 100, "start": 30 }, "ui": { "x": 320, "y": 60 } },
    { "id": "run",   "type": "toggle", "ui": { "x": 320, "y": 200 } },
    { "id": "cool",  "type": "compare", "params": { "op": "<", "b": 35, "hysteresis": 1 }, "ui": { "x": 320, "y": 320 } },
    { "id": "ok",    "type": "logic", "params": { "op": "and" }, "ui": { "x": 560, "y": 240 } },
    { "id": "tint",  "type": "select_color", "params": { "a": "#FF5A00", "b": "#FF1744" }, "ui": { "x": 560, "y": 420 } },
    { "id": "motor", "type": "motor", "ui": { "x": 820, "y": 60 } },
    { "id": "leds",  "type": "led_strip", "ui": { "x": 820, "y": 320 } }
  ],
  "links": [
    ["enc.position", "speed.in"], ["enc.button", "run.trigger"],
    ["temp.temperature", "cool.a"], ["run.state", "ok.a"], ["cool.out", "ok.b"],
    ["speed.value", "motor.speed"], ["ok.out", "motor.enable"],
    ["cool.out", "tint.cond"], ["tint.color", "leds.color"], ["tint.color", "enc.color"],
    ["speed.value", "leds.level"]
  ],
  "settings": [
    { "node": "cool", "param": "b", "label": "Temperature limit" },
    { "node": "speed", "param": "gain", "label": "Speed change per encoder step" },
    { "node": "motor", "param": "max_speed", "label": "Maximum speed" }
  ]
}
```

---

## 5. Driver system

### 5.1 Decision

The proposed hybrid is **accepted, with five refinements**:

1. **Declarative JSON drivers, interpreted on the device** for I2C devices, validated by a JSON Schema plus semantic
   checks. A driver is one file and becomes a node type `drv:<id>`.
2. **Native C node types** for on-board hardware, timing-critical things and devices whose logic does not fit the op
   set. Same node interface, one file plus one registration line.
3. Refinement – **the driver compiles at load time** into a compact op array and RPN bytecode. The JSON is never walked
   while polling, and all static errors (unknown names, bad expressions, time budget) surface at install, not at 3 a.m.
4. Refinement – **every driver carries its own test vectors** (recorded bus transcripts with expected outputs). They
   make a driver verifiable in CI and in the browser without the device, and the simulator replays them as a fake
   device. This is what lets an LLM (and a contributor without the part) get a driver right.
5. Refinement – **the same loader and interpreter run everywhere**: on the ESP32, in `caznic-tool` (CI), and as
   WebAssembly inside the app. There is exactly one implementation of the format.

Rejected alternatives: an embedded scripting language (Lua, Berry, MicroPython, WASM modules) — more flexible, but not
statically checkable, needs a sandbox with time and memory metering, is a much larger review surface for community
pull requests, and tempts authors to put behaviour into drivers that belongs in the graph. YAML or TOML — nicer to
type, but needs a second parser on the device; JSON plus a published JSON Schema gives editor completion and is what
LLMs produce most reliably.

Limits of the declarative format, by design: one device per file, I2C only, no interrupts, no algorithms with
iteration beyond bounded loops (sensor fusion, vendor ranging libraries such as VL53L1X, BNO08x SHTP). Those are native.

### 5.2 Coverage of the 15 owned breakouts

| Breakout | Driver | Kind | Notes |
|---|---|---|---|
| SHT40 | `sht40` | declarative | |
| VEML7700 (both shapes) | `veml7700` | declarative | |
| LPS33HW | `lps33hw` | declarative | |
| VL6180X | `vl6180x` | declarative | long init, ready polling |
| ICM-20948 | `icm20948` | declarative | bank switching, magnetometer at aux address 0x0C; pitch/roll from gravity, no fusion |
| MPR121 | `mpr121` | declarative | 12 bool outputs + `touched` mask |
| NeoSlider (seesaw) | `seesaw_neoslider` | declarative | output `position`, input `color` |
| Rotary encoder (seesaw) | `seesaw_encoder` | declarative | outputs `position`, `button`, input `color` |
| PCF8574 | `pcf8574` | declarative | 8 bool outputs (pins read), 8 bool inputs (pins driven) |
| ST25DV16K | `st25dv16k` | declarative, limited | presence and RF-field flag only; no NDEF (to verify the dynamic register in M3; drop the driver if it adds no value) |
| OLED 1.3" 128×64 SSD1306 | `ssd1306_128x64` | declarative (display profile) | |
| OLED 0.91" 128×32 SSD1306 | `ssd1306_128x32` | declarative (display profile) | |
| OLED 1.12" 128×128 SH1107 | `sh1107_128x128` | declarative (display profile, paged flush) | |
| RGB matrix IS31FL3741 13×9 | `is31fl3741` | **native** | Built (M15, `nodes/native/is31fl3741.c`): bar, colour or text (compact 3×5 digits stand still, long text scrolls); 351 PWM registers on two pages, only changed rows sent; Adafruit's pixel map with the rotated odd columns; GCC 24 at R_ISET 2.2 kΩ and a per-frame limiter (100 mA average, 250 mA busiest row); identified by its ID register. Descriptor carries a `driver` block like a generated one (DRIVERS.md "Native Qwiic drivers"). |
| PCA9546 mux | – | **native, part of `i2cbus`** | Not a node: a configuration declares `i2c.mux`, driver nodes pick `mux_ch`. |

Passive parts (hub, breakout, level booster) need nothing. Result: 13 declarative, 1 native driver, 1 bus feature.

### 5.3 Driver file format

Top-level keys (`*` = required):

| Key | Content |
|---|---|
| `driver`* | Format version, `1` |
| `id`* | `[a-z][a-z0-9_]{1,23}`; node type becomes `drv:<id>` |
| `version`* | Semver of this file |
| `name`* · `summary`* | Display name (≤ 24 chars) and one functional line (≤ 60 chars) |
| `category`* | `sensor` \| `input` \| `display` \| `light` \| `io` \| `actuator` |
| `vendor` · `links` | Free text; `links: { "product": url, "datasheet": url }` |
| `i2c`* | `addr`: selectable addresses, first is default · `aux`: further fixed addresses the device occupies · `speed`: maximum bus speed (default 400000) · `current_ma`: typical supply current for the rail budget |
| `params` | Parameters (types of §4.5). Usable in expressions by id. A change re-runs `init` unless `"live": true` and a `write` sequence exists |
| `outputs` | Output ports: `id`, `name`, `type`, `unit`, `range`, `decimals`, `widget`, `info` |
| `inputs` | Input ports: `id`, `name`, `type`, `default` |
| `vars` | Persistent numbers kept between sequence runs: `{ "name": initial }` |
| `detect` | Short op sequence that succeeds only on this device; used by the bus scan to suggest drivers |
| `init`* | Op sequence run after power-up, after a parameter change and after the device reappears |
| `poll` | `{ "every_ms": n, "ops": [...] }` – periodic sequence that sets outputs |
| `write` | `{ "min_ms": n, "ops": [...] }` – runs when an input value changed, at most every `min_ms` |
| `deinit` | Op sequence when the node is removed (display off, pixels off) |
| `seq` | Named sequences callable with `call` |
| `display` | Display profile (§5.3.3) |
| `actuator` | `{ "moves": "the relays", "safe": [templates] }`: what it moves and the byte templates (parameters only) the device sends to hold it (§3.8). Required for category `actuator`; needs `write` and a test vector with a `safe` transcript |
| `dashboard` | Composite widget hint, e.g. `{ "widget": "imu", "ports": { "pitch": "pitch", "roll": "roll" } }` |
| `safe` | Values for input ports to apply when an input is invalid (default: last value) |
| `tests`* for bundled drivers | Test vectors (§5.3.4) |

#### 5.3.1 Ops

Each op is an object whose first key is the verb.

| Op | Example | Meaning |
|---|---|---|
| write | `{ "w": "F6" }` | One write transaction (START, bytes, STOP). The value is a **byte template**: space-separated hex bytes; `{expr}` inserts one byte; `{expr:u16be}` / `u16le` / `u32be` / `u32le` inserts several. Max 64 bytes. |
| read | `{ "r": 6, "to": "d" }` | Read n bytes (≤ 64) into buffer `d`. |
| write-read | `{ "w": "2D", "r": 14, "to": "d" }` | Write, repeated START, read (register read). |
| aux address | `{ "w": "31 08", "at": "0x0C" }` | Any bus op may address one of the declared `aux` addresses. |
| writes | `{ "writes": ["02 07 01", "02 08 01"] }` | Several write transactions; for long init tables. |
| wait | `{ "wait": 10 }` | Milliseconds, fractions allowed (`0.5`). |
| set | `{ "set": { "temperature": "-45 + 175 * u16be(d,0) / 65535" } }` | Evaluate expressions and assign. A name is an output port, a `vars` entry, or else a local of this run. Assigning `nan` to an output marks it invalid. |
| check | `{ "check": "u8(id,0) == 0xB4", "else": "wrong chip id" }` | Abort the sequence with this message if false. |
| if | `{ "if": "u8(m,0) & 1", "then": [...], "else": [...] }` | Conditional. |
| until | `{ "until": "u8(s,0) & 4", "do": [...], "timeout": 50, "every": 2 }` | Run `do`, test, repeat every `every` ms until true. `timeout` (ms) is mandatory; reaching it fails the sequence. |
| repeat | `{ "repeat": 12, "as": "k", "do": [...] }` | Fixed-count loop (≤ 64), counter in local `k`. |
| call | `{ "call": "pixels" }` | Run a named sequence from `seq` (depth ≤ 4, shares locals). |
| fb | `{ "fb": { "prefix": "40", "chunk": 32 } }` | Display only: send the whole framebuffer in chunks, each preceded by `prefix`. |
| fb_pages | `{ "fb_pages": { "cmd": "00 {0xB0 + page} 10 00", "prefix": "40", "chunk": 32 } }` | Display only: per 8-pixel page, send `cmd`, then that page's bytes in chunks. |

A NACK or bus error in any bus op aborts the sequence.

#### 5.3.2 Complete examples

**SHT40** – simple sensor, command / wait / read, CRC check.

```json
{
  "$schema": "https://caznic.xyz/schema/driver-1.schema.json",
  "driver": 1, "id": "sht40", "version": "1.0.0",
  "name": "SHT40", "summary": "Temperature and humidity", "category": "sensor",
  "vendor": "Sensirion", "links": { "product": "https://www.adafruit.com/product/4885" },
  "i2c": { "addr": ["0x44"], "current_ma": 1 },
  "outputs": [
    { "id": "temperature", "name": "Temperature", "type": "num", "unit": "°C", "range": [-40, 125], "decimals": 1, "widget": "thermo" },
    { "id": "humidity", "name": "Humidity", "type": "num", "unit": "%", "range": [0, 100], "decimals": 0, "widget": "bar" }
  ],
  "detect": [ { "w": "89" }, { "wait": 1 }, { "r": 6, "to": "d" }, { "check": "crc8(d,0,2,0x31,0xFF) == u8(d,2)" } ],
  "init":   [ { "w": "94" }, { "wait": 1 } ],
  "poll": { "every_ms": 500, "ops": [
    { "w": "FD" }, { "wait": 10 }, { "r": 6, "to": "d" },
    { "check": "crc8(d,0,2,0x31,0xFF) == u8(d,2) && crc8(d,3,2,0x31,0xFF) == u8(d,5)", "else": "CRC error" },
    { "set": {
        "temperature": "-45 + 175 * u16be(d,0) / 65535",
        "humidity": "clamp(-6 + 125 * u16be(d,3) / 65535, 0, 100)" } }
  ] },
  "tests": [
    { "name": "25 °C, 50 %",
      "init": ["w 94"],
      "poll": ["w FD", "r 66 66 93 72 B0 DC"],
      "expect": { "temperature": [25.0, 0.01], "humidity": [50.0, 0.01] } }
  ]
}
```

**Adafruit NeoSlider (seesaw)** – protocol with delays between write and read, an output and an input on one device.

```json
{
  "driver": 1, "id": "seesaw_neoslider", "version": "1.0.0",
  "name": "NeoSlider", "summary": "Slide potentiometer with 4 RGB pixels", "category": "input",
  "vendor": "Adafruit", "links": { "product": "https://www.adafruit.com/product/5295" },
  "i2c": { "addr": ["0x30", "0x31", "0x32", "0x33", "0x34", "0x35", "0x36", "0x37"], "current_ma": 45 },
  "params": [
    { "id": "reverse", "name": "Reverse direction", "type": "bool", "default": false }
  ],
  "outputs": [
    { "id": "position", "name": "Position", "type": "num", "unit": "%", "range": [0, 100], "decimals": 0, "widget": "slider" }
  ],
  "inputs": [
    { "id": "color", "name": "Pixel color", "type": "color", "default": "#000000" }
  ],
  "seq": {
    "pixels": [
      { "w": "0E 04 00 00 {g(color)} {r(color)} {b(color)} {g(color)} {r(color)} {b(color)} {g(color)} {r(color)} {b(color)} {g(color)} {r(color)} {b(color)}" },
      { "w": "0E 05" }
    ]
  },
  "detect": [
    { "w": "00 01" }, { "wait": 1 }, { "r": 1, "to": "id" },
    { "check": "u8(id,0) == 0x55 || (u8(id,0) >= 0x84 && u8(id,0) <= 0x88)" }
  ],
  "init": [
    { "w": "00 7F FF" }, { "wait": 20 },
    { "w": "00 01" }, { "wait": 1 }, { "r": 1, "to": "id" },
    { "check": "u8(id,0) == 0x55 || (u8(id,0) >= 0x84 && u8(id,0) <= 0x88)", "else": "not a seesaw device" },
    { "w": "0E 01 0E" }, { "w": "0E 02 01" }, { "w": "0E 03 00 0C" },
    { "call": "pixels" }
  ],
  "poll": { "every_ms": 20, "ops": [
    { "w": "09 19" }, { "wait": 1 }, { "r": 2, "to": "a" },
    { "set": { "raw": "u16be(a,0) / 1023 * 100" } },
    { "set": { "position": "reverse ? 100 - raw : raw" } }
  ] },
  "write": { "min_ms": 40, "ops": [ { "call": "pixels" } ] },
  "deinit": [ { "w": "0E 04 00 00 00 00 00 00 00 00 00 00 00 00 00 00" }, { "w": "0E 05" } ],
  "tests": [
    { "name": "slider at mid position",
      "init": ["w 00 7F FF", "w 00 01", "r 55", "w 0E 01 0E", "w 0E 02 01", "w 0E 03 00 0C",
               "w 0E 04 00 00 00 00 00 00 00 00 00 00 00 00 00 00", "w 0E 05"],
      "poll": ["w 09 19", "r 02 00"],
      "expect": { "position": [50.05, 0.1] } }
  ]
}
```

Seesaw facts used (from the test suite, which ran on this board): register = `[module, function]`; SW reset
`00 7F FF`; hardware id at `00 01` (0x55 or 0x84–0x88); NeoPixel module 0x0E (pin 01, speed 02, buffer length 03,
buffer 04, show 05), pixel pin 14 with 4 pixels, GRB order; analog read module 0x09, function `0x07 + pin 18`.
`seesaw_encoder.json` is the same pattern: pixel pin 6 with 1 pixel, button on GPIO 24 (`01 03 01 00 00 00`,
`01 0B 01 00 00 00`, `01 05 01 00 00 00`), position `11 30` → `-s32be(p,0)`, button `!(u8(gp,0) & 1)` from `01 04`.

**ICM-20948** – register banks, three axes, parameters in init, second address.

```json
{
  "driver": 1, "id": "icm20948", "version": "1.0.0",
  "name": "ICM-20948", "summary": "9-axis motion sensor", "category": "sensor",
  "vendor": "TDK InvenSense", "links": { "product": "https://www.adafruit.com/product/4554" },
  "i2c": { "addr": ["0x69", "0x68"], "aux": ["0x0C"], "current_ma": 4 },
  "params": [
    { "id": "accel_range", "name": "Acceleration range", "type": "enum", "default": 0,
      "options": [ { "v": 0, "label": "±2 g" }, { "v": 1, "label": "±4 g" }, { "v": 2, "label": "±8 g" }, { "v": 3, "label": "±16 g" } ] },
    { "id": "gyro_range", "name": "Rotation range", "type": "enum", "default": 0,
      "options": [ { "v": 0, "label": "±250 °/s" }, { "v": 1, "label": "±500 °/s" }, { "v": 2, "label": "±1000 °/s" }, { "v": 3, "label": "±2000 °/s" } ] }
  ],
  "outputs": [
    { "id": "pitch", "name": "Pitch", "type": "num", "unit": "°", "range": [-90, 90], "decimals": 0 },
    { "id": "roll",  "name": "Roll",  "type": "num", "unit": "°", "range": [-180, 180], "decimals": 0 },
    { "id": "ax", "name": "Accel X", "type": "num", "unit": "g", "range": [-2, 2], "decimals": 2 },
    { "id": "ay", "name": "Accel Y", "type": "num", "unit": "g", "range": [-2, 2], "decimals": 2 },
    { "id": "az", "name": "Accel Z", "type": "num", "unit": "g", "range": [-2, 2], "decimals": 2 },
    { "id": "gx", "name": "Gyro X", "type": "num", "unit": "°/s", "range": [-250, 250], "decimals": 0 },
    { "id": "gy", "name": "Gyro Y", "type": "num", "unit": "°/s", "range": [-250, 250], "decimals": 0 },
    { "id": "gz", "name": "Gyro Z", "type": "num", "unit": "°/s", "range": [-250, 250], "decimals": 0 },
    { "id": "mx", "name": "Mag X", "type": "num", "unit": "µT", "range": [-100, 100], "decimals": 0 },
    { "id": "my", "name": "Mag Y", "type": "num", "unit": "µT", "range": [-100, 100], "decimals": 0 },
    { "id": "mz", "name": "Mag Z", "type": "num", "unit": "µT", "range": [-100, 100], "decimals": 0 },
    { "id": "temperature", "name": "Temperature", "type": "num", "unit": "°C", "range": [-40, 85], "decimals": 1 }
  ],
  "dashboard": { "widget": "imu", "ports": { "pitch": "pitch", "roll": "roll" } },
  "seq": { "bank0": [ { "w": "7F 00" } ], "bank2": [ { "w": "7F 20" } ] },
  "detect": [ { "w": "7F 00" }, { "w": "00", "r": 1, "to": "who" }, { "check": "u8(who,0) == 0xEA" } ],
  "init": [
    { "call": "bank0" },
    { "w": "00", "r": 1, "to": "who" }, { "check": "u8(who,0) == 0xEA", "else": "wrong chip id" },
    { "w": "06 80" }, { "wait": 50 },
    { "call": "bank0" },
    { "w": "06 01" }, { "w": "07 00" }, { "w": "03 00" }, { "w": "0F 02" },
    { "call": "bank2" },
    { "w": "01 {(gyro_range << 1) | 1}" },
    { "w": "14 {(accel_range << 1) | 1}" },
    { "call": "bank0" },
    { "wait": 10 },
    { "w": "31 08", "at": "0x0C" }
  ],
  "poll": { "every_ms": 20, "ops": [
    { "w": "2D", "r": 14, "to": "d" },
    { "set": { "ka": "16384 / pow(2, accel_range)", "kg": "131 / pow(2, gyro_range)" } },
    { "set": {
        "ax": "s16be(d,0) / ka", "ay": "s16be(d,2) / ka", "az": "s16be(d,4) / ka",
        "gx": "s16be(d,6) / kg", "gy": "s16be(d,8) / kg", "gz": "s16be(d,10) / kg",
        "temperature": "s16be(d,12) / 333.87 + 21" } },
    { "set": {
        "pitch": "deg(atan2(-ax, sqrt(ay*ay + az*az)))",
        "roll": "deg(atan2(ay, az))" } },
    { "w": "10", "r": 9, "to": "m", "at": "0x0C" },
    { "if": "u8(m,0) & 1", "then": [
      { "set": { "mx": "s16le(m,1) * 0.15", "my": "s16le(m,3) * 0.15", "mz": "s16le(m,5) * 0.15" } } ] }
  ] },
  "tests": [
    { "name": "flat on the table, 1 g on Z",
      "poll": ["w 2D", "r 00 00 00 00 40 00 00 00 00 00 00 00 00 00", "w@0C 10", "r 00 00 00 00 00 00 00 00 00"],
      "expect": { "az": [1.0, 0.001], "pitch": [0, 0.1], "roll": [0, 0.1], "temperature": [21.0, 0.01] } }
  ]
}
```

Register facts used: bank select `0x7F = bank << 4`; WHO_AM_I `0x00 = 0xEA`; PWR_MGMT_1 `0x06` (0x80 reset, 0x01
wake); PWR_MGMT_2 `0x07`; USER_CTRL `0x03`; INT_PIN_CFG `0x0F = 0x02` (bypass, the AK09916 appears at 0x0C); bank 2
GYRO_CONFIG_1 `0x01`, ACCEL_CONFIG `0x14`; data from `0x2D`; AK09916 CNTL2 `0x31 = 0x08` (100 Hz), ST1…ST2 from `0x10`.

**VL6180X** – 16-bit register addresses, long conditional init, polling a ready bit.

```json
{
  "driver": 1, "id": "vl6180x", "version": "1.0.0",
  "name": "VL6180X", "summary": "Laser distance, 5–200 mm", "category": "sensor",
  "vendor": "STMicroelectronics", "links": { "product": "https://www.adafruit.com/product/3316" },
  "i2c": { "addr": ["0x29"], "current_ma": 25 },
  "outputs": [
    { "id": "distance", "name": "Distance", "type": "num", "unit": "mm", "range": [0, 200], "decimals": 0, "widget": "bar",
      "info": "No value when nothing is in range." }
  ],
  "detect": [ { "w": "00 00", "r": 1, "to": "id" }, { "check": "u8(id,0) == 0xB4" } ],
  "init": [
    { "w": "00 00", "r": 1, "to": "id" }, { "check": "u8(id,0) == 0xB4", "else": "wrong chip id" },
    { "w": "00 16", "r": 1, "to": "fresh" },
    { "if": "u8(fresh,0) & 1", "then": [
      { "writes": [
        "02 07 01", "02 08 01", "00 96 00", "00 97 FD", "00 E3 00", "00 E4 04", "00 E5 02", "00 E6 01",
        "00 E7 03", "00 F5 02", "00 D9 05", "00 DB CE", "00 DC 03", "00 DD F8", "00 9F 00", "00 A3 3C",
        "00 B7 00", "00 BB 3C", "00 B2 09", "00 CA 09", "01 98 01", "01 B0 17", "01 AD 00", "00 FF 05",
        "01 00 05", "01 99 05", "01 A6 1B", "01 AC 3E", "01 A7 1F", "00 30 00",
        "00 11 10", "01 0A 30", "00 3F 46", "00 31 FF", "00 41 63", "00 2E 01", "00 1B 09", "00 3E 31",
        "00 14 24" ] },
      { "w": "00 16 00" } ] }
  ],
  "poll": { "every_ms": 50, "ops": [
    { "until": "u8(s,0) & 1", "do": [ { "w": "00 4D", "r": 1, "to": "s" } ], "timeout": 30, "every": 1 },
    { "w": "00 18 01" },
    { "until": "u8(s,0) & 4", "do": [ { "w": "00 4F", "r": 1, "to": "s" } ], "timeout": 50, "every": 2 },
    { "w": "00 62", "r": 1, "to": "mm" },
    { "w": "00 4D", "r": 1, "to": "st" },
    { "w": "00 15 07" },
    { "set": { "distance": "(u8(st,0) >> 4) == 0 ? u8(mm,0) : nan" } }
  ] },
  "tests": [
    { "name": "target at 87 mm",
      "poll": ["w 00 4D", "r 01", "w 00 18 01", "w 00 4F", "r 04", "w 00 62", "r 57", "w 00 4D", "r 01", "w 00 15 07"],
      "expect": { "distance": [87, 0] } },
    { "name": "nothing in range",
      "poll": ["w 00 4D", "r 01", "w 00 18 01", "w 00 4F", "r 04", "w 00 62", "r FF", "w 00 4D", "r B1", "w 00 15 07"],
      "expect": { "distance": null } }
  ]
}
```

**SSD1306 128×64** – display profile: init, flush, a live parameter.

```json
{
  "driver": 1, "id": "ssd1306_128x64", "version": "1.0.0",
  "name": "OLED 128×64", "summary": "Monochrome display, 1.3 inch", "category": "display",
  "vendor": "Adafruit (SSD1306)", "links": { "product": "https://www.adafruit.com/product/938" },
  "i2c": { "addr": ["0x3D", "0x3C"], "current_ma": 20 },
  "params": [
    { "id": "contrast", "name": "Brightness", "type": "num", "min": 0, "max": 255, "step": 1, "default": 207, "live": true, "setting": true },
    { "id": "flip", "name": "Rotate 180°", "type": "bool", "default": false }
  ],
  "display": {
    "width": 128, "height": 64, "layout": "pages", "max_fps": 10,
    "flush": [
      { "w": "00 21 00 7F 22 00 07" },
      { "fb": { "prefix": "40", "chunk": 32 } }
    ]
  },
  "detect": [ { "w": "00 E3" } ],
  "init": [
    { "w": "00 AE D5 80 A8 3F D3 00 40 8D 14 20 00 DA 12 81 {contrast} D9 F1 DB 40 A4 A6 2E" },
    { "w": "00 {flip ? 0xA0 : 0xA1} {flip ? 0xC0 : 0xC8}" },
    { "w": "00 AF" }
  ],
  "write": { "min_ms": 100, "ops": [ { "w": "00 81 {contrast}" } ] },
  "deinit": [ { "w": "00 AE" } ],
  "tests": [
    { "name": "init sequence",
      "init": ["w 00 AE D5 80 A8 3F D3 00 40 8D 14 20 00 DA 12 81 CF D9 F1 DB 40 A4 A6 2E", "w 00 A1 C8", "w 00 AF"],
      "expect": {} }
  ]
}
```

- `layout: "pages"`: the framebuffer is `width × height / 8` bytes, page-major, one byte = 8 vertical pixels with the
  LSB on top (SSD1306, SH1106, SH1107). Further layouts can be added without changing the format.
- A driver with a `display` block does not declare `inputs`; it gets the standard display ports (§4.5). The native
  screens service (`services/screens.c`, on `gfx`) draws the screen shown, the device menu or a note into the
  framebuffer; `drv_display` runs `flush` when the pixels changed, at most `max_fps` times per second. The same
  screens code, compiled to WebAssembly (`sim/js/wasm/caznic-gfx.mjs`, `@caznic/sim/gfx`), draws the app's mirror
  from the view the device sends (`disp` frame, `ui`) and the inspector's preview.
- `ssd1306_128x32.json` differs in `A8 1F`, `DA 02`, the page window `22 00 03` and the size.
  `sh1107_128x128.json` uses init `00 AE D5 51 20 81 4F AD 8A A0 C0 DC 00 D3 00 D9 22 DB 35 A8 7F A4 A6`, then `00 AF`,
  and `"flush": [ { "fb_pages": { "cmd": "00 {0xB0 + page} 10 00", "prefix": "40", "chunk": 32 } } ]`.

#### 5.3.3 Dashboard widget hints

`widget` on an output port: `value` (default), `bar`, `gauge`, `thermo`, `slider`, `dial`, `toggle`, `touch`, `color`,
`spark`. The driver-level `dashboard` block selects a composite widget that replaces the per-port ones: `imu` (3D cube
from `pitch`, `roll`), `touchpad` (bit mask), `display` (mirror of the lines sent to a display). Unknown hints fall
back to `value`, so drivers stay forward compatible.

#### 5.3.4 Test vectors

```jsonc
{ "name": "25 °C, 50 %",
  "params": {},                         // parameter values for this test (default: defaults)
  "inputs": {},                         // input port values (for `write`)
  "init": ["w 94"],                     // expected bus traffic of init, in order (optional)
  "poll": ["w FD", "r 66 66 93 72 B0 DC"],  // expected bus traffic of one poll
  "write": [],                          // expected traffic of one write run (optional)
  "safe": ["w FD 10"],                  // actuators: traffic of the safe bytes, after the poll
  "expect": { "temperature": [25.0, 0.01], "humidity": [50.0, 0.01] } }  // [value, tolerance], true/false, or null = invalid
```

Transcript lines: `w <bytes>` = the driver must write exactly these bytes (`??` matches any byte); `r <bytes>` = the
device answers the next read with these bytes; `w@0C …` / `r@0C …` for an aux address. Recording a transcript from a
real device is one command (`drv.test` with `trace: true`, §6.3) and the app offers "Copy as test vector".

### 5.4 On-device interpreter

**Load** (`drv_load.c`), run once per driver at boot or install:

1. Parse JSON (cJSON, PSRAM), check structure and limits.
2. Build symbol tables: params, inputs, outputs, vars, buffers (every `to` name; size = largest read), locals.
3. Compile every byte template into segments (literal bytes, expression + encoding).
4. Compile every expression into RPN bytecode with resolved symbol slots. Unknown identifiers, wrong argument counts
   and type errors (buffer used as number) are load errors with a JSON pointer: `/poll/ops/4/set/humidity`, column n.
5. Flatten ops into one array per sequence (`{kind, a, b, expr, bytes, firstChild, childCount}`).
6. Static analysis: nesting depth ≤ 4; no recursive `call`; **worst-case duration** of each sequence = Σ waits +
   Σ `until` timeouts + repeat multipliers + 1 ms per bus op, must fit the budget below; bus ops only to own or `aux`
   addresses.
7. Generate the node type descriptor (ports, params, hints) and register `drv:<id>` in the catalog.

The loaded model is a few hundred bytes to a few kB; the JSON tree is freed.

**Execute** (`drv_exec.c`): a loop over the flattened op array with an explicit frame stack of depth 4. No recursion,
no allocation. Bus ops go through `i2cbus` (mutex per transaction, mux channel handled there).

| Limit | Value |
|---|---|
| File size | 16 kB |
| Ops per driver (all sequences) | 512 |
| Bytes per write / read transaction | 64 / 64 |
| Buffers · total buffer bytes | 8 · 256 |
| Ports (in + out) · params · vars · locals | 24 · 16 · 16 · 16 |
| Expression length · stack depth | 96 tokens · 16 |
| Duration budget: `detect` · `init` · `poll` · `write` · `deinit` | 100 ms · 2000 ms · 150 ms · 100 ms · 100 ms |
| Op executions per run (runtime guard) | 2000 |
| `poll.every_ms` | ≥ 10 |

**Reach.** A driver is data. It can address only its own I2C address and its declared `aux` addresses (claimed as
resources, so ICM-20948 blocks 0x0C); never 0x45 or the mux. A J40 driver reaches only its chip select (and IO2) or
the J40 UART. It has no access to pins, memory, files or other nodes. Every buffer access is bounds-checked (`range`
error). Loops are bounded statically and by the runtime guard. A broken or hostile driver can at worst make its own
node fail, but it can command the device it addresses: a driver on SPI or the UART that sends bytes is marked "can
command the attached device" (`driver.commands`), and the app says so instead of calling it sandboxed.

**Runtime errors** are reported per node: `{seq, op, code, msg}` with `code` ∈ `nack`, `bus`, `timeout`, `check`,
`range`, `budget`; `op` is the path of the failing op (`poll/4`, `init/5/then/0`). Three failed polls in a row →
node `missing`, outputs invalid, re-probe every second (§3.8). A failing `init` → node `error`, retried every 5 s.
With `trace: true` (driver development) every bus transaction is recorded: address, bytes written, bytes read, duration.

### 5.5 Expression language

One language for drivers and for the `expression` node. Pure, side-effect free, evaluated in double precision
(exact for 32-bit integers), converted to float32 when assigned to a port.

- Literals: decimal (`1.5`, `1e-3`), hex (`0x1F`), `true`, `false`, `nan`.
- Operators by precedence: `!` `~` unary `-` · `*` `/` `%` · `+` `-` · `<<` `>>` · `<` `<=` `>` `>=` · `==` `!=` · `&` ·
  `^` · `|` · `&&` · `||` · `?:`. Bit operators work on the value truncated to uint32.
- Byte decoding (buffer, offset): `u8` `s8` `u16be` `u16le` `s16be` `s16le` `u24be` `u24le` `s24be` `s24le` `u32be`
  `u32le` `s32be` `s32le`; `bits(x, lsb, count)`; `sx(x, bits)` sign-extend; `len(buf)`;
  `crc8(buf, offset, count, poly, init)`.
- Math: `min` `max` `clamp(x, lo, hi)` `abs` `floor` `ceil` `round` `sqrt` `pow` `exp` `ln` `log10` `sin` `cos`
  `atan2` `deg` `rad` `isnan`.
- Color: `r(c)` `g(c)` `b(c)` (0–255) and `rgb(r, g, b)`.
- Identifiers: params, inputs, outputs (last value), vars, locals, buffers (only as first argument of a decode
  function), in `repeat` the counter, in `fb_pages` the built-in `page`.
- Division by zero and invalid math give `nan`.

### 5.6 Native drivers and node I/O hooks

Devices that need I2C but do not fit the format are native node types (§4.4) with the optional I/O hooks that
`drv_node.c` itself uses, so native and declarative drivers are scheduled identically by the `io` task:

```c
typedef struct {
  uint32_t everyMs;                          // poll period, 0 = no polling
  err_t ( *start )( node_ctx_t * t_n );      // init the device (io task)
  err_t ( *poll )( node_ctx_t * t_n );       // read the device, publish outputs with nodePublish()
  err_t ( *write )( node_ctx_t * t_n );      // inputs changed
  void  ( *stop )( node_ctx_t * t_n );
} node_io_t;
```

**Adding a native driver** = one file `nodes/native/<name>.c` (descriptor JSON, state, `node_type_t`, `node_io_t`,
using only `i2cbus.h` and `gfx.h`) + one line in `node_list.def`. It needs a firmware build and flash; the web app
then picks it up from the device catalog with no frontend change.

### 5.7 Bundling, installing, versioning

- **Single source**: `CaznicOS/drivers/*.json`. The firmware build embeds all of them; the app build imports all of
  them (palette while offline, install/update source). `tools/check-drivers.mjs` fails the build if a file is invalid.
- **Install at runtime**: `drv.install` transfers a file, the device loads it (all checks of §5.4), stores it in
  `/drv/<id>.json`, registers or replaces the node type and emits `catalog.changed`. No reboot, no reflash. If a
  running graph uses the driver, its nodes are restarted with the new version.
- **Precedence**: installed beats bundled when its `version` is higher; equal ids with lower version are refused
  unless `force: true`.
- **Automatic install**: when the app loads a configuration that uses `drv:x` and the device lacks it (or has an
  older version than the app bundles), the session installs it first and says so in the activity feed.
- **Compatibility**: `driver: 1` files stay loadable forever. `hello.drv_caps` reports the interpreter level, 2 since
  M25: level 1 covers the ops and functions up to M21 (the J40 ones included), level 2 the `actuator` block (M22). A
  device ignores unknown top-level keys, so a level-1 firmware would run an actuator without its hold: an actuator
  file must say `"requires": 2`, which such a firmware refuses. A later new op or function raises the level again in
  the same way. A device refuses an op it does not know; unknown hint values are ignored.
- **Remove**: `drv.remove` deletes the file; refused while the running or active configuration uses it.

### 5.8 CI for drivers

For every file in `drivers/`: (1) JSON Schema validation (ajv), (2) `caznic-tool check-driver` = the real loader with
all static checks, (3) every test vector executed by the real interpreter against the strict fake bus, (4) id equals
file name, version is valid semver and was bumped if the file changed, (5) at least one test vector with a non-empty
`expect` for non-display drivers. The same command runs locally: `npm run check:drivers`.

**Contributing a driver** (documented in `DRIVERS.md`): copy the closest example, edit, validate in the app
(Device panel → Drivers → "Load file", works with the simulator), test on the real part, copy the recorded test
vector into the file, open a pull request with the single file.

### 5.9 How an LLM develops a driver (via MCP, §8.4)

1. `drivers_guide` → format reference, op and function tables, the five examples, the JSON Schema.
2. `i2c_scan` → addresses on the bus and which known drivers match. `i2c_transfer` → raw probing (read the ID
   register, try a measurement command) to confirm the datasheet understanding. A module on J40: `spi_transfer`
   (chip select, clock, mode, D/C) or `uart_transfer` (baud, format, send, receive).
3. Write the driver JSON.
4. `drivers_validate {json}` → runs loader and embedded tests in the app's WASM core; returns precise errors
   (JSON pointer, column, message). Works with no device connected.
5. `drivers_test {json, addr}` (J40: `{json, cs?}`) → the device loads the driver into RAM only, runs `detect`,
   `init` and n polls with tracing, and returns outputs plus the full bus trace. Nothing is stored. Iterate from
   step 3.
6. `drivers_test {..., as_test_vector: true}` → returns a ready `tests` entry recorded from the real device.
7. `drivers_install {json}` → stored on the device and in the app's local driver library; the node type appears in
   the palette, visibly, while the user watches.
8. `graph_add_node {type: "drv:<id>"}` and wire it; `live_read` to confirm values.
9. `drivers_get {id}` → the finished file; the AI writes it into `drivers/` of the repository for a pull request.
   (People use Export in the Drivers panel, which opens a save dialog; that is not an MCP tool.)

A code package follows the same steps with `drivers_build` between writing and validating; DRIVERS.md "Code" lists
them (§5.10).

### 5.10 Code blocks (M23)

Where the declarative format cannot drive a device, or a block needs real computation, a package of C sources builds
to a WebAssembly module (proposal §1). The guide for authors, people and AI alike, is DRIVERS.md
["Code"](DRIVERS.md#code) (`drivers_guide {section: "code"}`); the protocol is in PROTOCOL.md.

- **VM**: WAMR 2.4.6, the fast interpreter with instruction metering, vendored in `firmware/components/wamr` with one
  patch (it writes the remaining instruction count back, so the count used can be read). One engine runs in the
  ESP32 firmware, the host tests and `caznic-tool`, and the Emscripten simulator. The 26 `cz` imports are raw natives
  that check every pointer themselves. Each instance has exactly 128 kB of linear memory; every call has an
  instruction budget and an import-time budget (`hello.code.budgets`).
- **Where it runs**: all VM work runs as jobs in the `drvvm` task (§3.4). The io task's hooks post a job and return
  `ERR_PENDING` until its result is there, so the io schedule never waits for code; outputs reach the graph one tick
  later. A trap or an exhausted budget puts the node in `error`, sends an actuator's safe bytes and starts a fresh
  instance after 5 s; three in a row stop the node (`stopped`) until the next graph swap. While an actuator is held,
  code can only read.
- **Packages** travel as manifest plus module (the module's SHA-256 is in the manifest and checked on the device), are
  stored as `/drv/<id>.json` and `/drv/<id>.wasm`, and keep a small store in `/kv/<id>.json`. A configuration holds at
  most 4 packages and 6 code blocks.
- **Native back end**: bundled, reviewed packages (`drivers/<id>/` with `"native": true`) compile into the firmware
  from the same sources (`native_packages.cmake`) and run without the VM, with the import-time budget only and one
  instance per package. The firmware bundles `bno085` and `icm20948_fusion` (M24).
- **Building**: `@caznic/sdk` builds with clang and wasm-ld of LLVM 21 compiled to WebAssembly (`@yowasp/clang`), so
  Node and the desktop app (`drivers_build`) give byte-identical modules. `caznic-tool driver check|test|build`
  checks packages on the host, on either back end.

---

## 6. Link protocol

One protocol, identical over USB and BLE. JSON was chosen over a binary encoding: it is debuggable with a serial
terminal, trivial for the web app and for LLM tooling, and the data rates are small (a 30-value telemetry frame at
20 Hz is about 5 kB/s).

### 6.1 Framing and transports

- A message is one line of UTF-8 JSON terminated by `\n`. **Maximum line length 2048 bytes.** JSON never contains a
  raw newline, so `\n` is an unambiguous delimiter and the stream resynchronises by itself after garbage.
- The receiver ignores every line that does not start with `{` (the ROM bootloader prints text on USB after a reset).
- **USB**: USB-Serial-JTAG (VID `0x303A`, PID `0x1001`), a plain byte stream; baud rate irrelevant. ESP-IDF logs go to
  UART0 (J40 pins 11/12), never to USB; while a module uses the J40 UART those pads belong to it (DRIVERS.md).
- **BLE**: Nordic UART Service, the same UUIDs the test firmware used successfully. Service
  `6e400001-b5a3-f393-e0a9-e50e24dcca9e`; RX `6e400002-…` (write with response, app → device); TX `6e400003-…`
  (notify, device → app). Name `Caznic-XXXX`. Preferred ATT MTU 247. The device splits lines into notifications of
  MTU − 3 bytes; the app writes lines in pieces of at most 240 bytes; both sides reassemble at `\n`.
- **TX priority** on the device: responses > events > `sys` frames > `val` frames. A `val` frame is dropped, never
  queued, if the previous one has not left; nothing else is ever dropped.
- Both transports may be connected at once. Reading is open to both; **one session holds control** (the last `hello`
  with `control: true`). Mutating commands from the other link fail with `busy`.
- **Heartbeat**: the controlling app sends `ping` at least every second when idle. No request for 3 s = link lost
  (§3.8d).

### 6.2 Message shapes

```jsonc
// request (app → device). "req" is chosen by the app (uint32) and echoed. It is not called "id" because arguments sit
// beside it and several commands take an "id" argument (cfg.read, drv.remove, …).
{ "req": 12, "cmd": "graph.param", "node": "motor", "param": "max_speed", "value": 80 }
// success / failure
{ "req": 12, "ok": true, "r": { } }
{ "req": 12, "ok": false, "err": { "code": "invalid_graph", "msg": "2 problems", "details": [ { "rule": "type", "node": "leds", "port": "color", "msg": "num cannot feed color" } ] } }
// unsolicited (device → app), "t" = type
{ "t": "val", "g": 7, "ms": 123456, "v": [1840, 60, true, null, "#FF5A00", "23.5 °C"] }
{ "t": "sys", "ms": 123456, "cfg": "default", "preview": false,
  "safety": { "state": "ok", "faults": [], "armed": false, "stopped": false },
  "motor": "running", "rails": { "3v3": true, "5v": true, "mot": true, "brush": false },
  "bat": { "v": 24.1, "i": 3.2, "src": "bat" }, "temp": { "ntc": 31.0, "chip": 41.5, "ina": 33.0 },
  "tick_us": 310, "tick_max_us": 720, "i2c_err": 0 }
{ "t": "evt", "k": "node", "node": "temp", "state": "missing", "err": { "seq": "poll", "op": "poll/0", "code": "nack" } }
```

Up to 4 requests may be in flight per link; responses come in request order.

**Telemetry.** `sub.set` selects ports and a rate; the response returns the **map**, the ordered list of port keys the
`v` array refers to. `null` = invalid. `g` is the graph generation: after a hot swap the device sends
`{ "t": "evt", "k": "sub.map", "g": 8, "map": [...] }` before the first frame of the new generation. Rates: `val` up to
50 Hz on USB and 20 Hz on BLE (the device caps), `sys` 2 Hz. A frame that would exceed one line is split
(`"o": <offset into the map>`). Optional LED mirror: `{ "t": "led", "px": "<hex RRGGBB per pixel>" }`, ≤ 10 Hz, only
when changed. Optional display mirror: `{ "t": "disp", "node": "oled", "lines": ["1840 rpm", "", "", ""], "bar": 60 }`.

**Events** (`k`): `node` (state change: `ok`, `init`, `missing`, `error`, `overrun`, `disarmed`), `safety` (fault
raised/cleared, stop, reset, inhibit, armed), `motor` (state change), `button` (`{btn, down, virtual}`), `graph.changed`
(`{g, by}`), `sub.map`, `cfg.changed` (list changed, active changed, reverted, set values, hardware profile),
`catalog.changed` (`{hash}`), `session` (control lost), `log` (`{lvl, msg}`).

### 6.3 Commands

`C` = needs control. Large documents never travel inline; they are staged with `xfer.*` and referenced by handle `x`.

**Session and system**

| `cmd` | Arguments | Result `r` |
|---|---|---|
| `hello` | `client` ("web 1.0.0"), `control` bool | `proto` 1 · `fw` · `build` · `board` "main-pcb-v2" · `name` · `mac` · `caps` (["ble", "values"], "sim" after "ble" in the simulator, "code" at the end with the code-block VM) · `code?` {abi, budgets} with "code" · `cfg_formats` [1] · `drv_caps` 2 · `catalog_hash` · `limits` {line, chunk, nodes, links, …} · `safe_mode` · `boot_note` · `control` |
| `ping` | – | `{ms}` |
| `sys.get` | – | Settings `{name, protect:{current_a, peak_a, peak_ms, cells, cell_min_v, ntc_max_c}, power:{sleep_after_min}, ble:{mode}}` + chip info, flash/PSRAM size, reset reason, storage usage |
| `sys.set` C | any subset of the settings | applied + stored |
| `sys.reboot` C | `mode`: `normal` \| `bootloader` \| `safe` | reboots after the response |
| `sys.sleep` C | – | deep sleep after the response |
| `sys.factory_reset` C | `confirm`: "erase" | erases `storage`, reboots |
| `sys.log` | `n` | last n log lines |

**Catalog**

| `cmd` | Arguments | Result |
|---|---|---|
| `catalog.get` | – | `{x, size, crc, hash}` – transfer handle of the catalog JSON (array of node type descriptors) |

**Configurations (stored)**

| `cmd` | Arguments | Result |
|---|---|---|
| `cfg.list` | – | `{active, items: [{id, name, note, size, crc, builtin}]}` |
| `cfg.read` | `id` | `{x, size, crc}` |
| `cfg.write` C | `x` (staged document), `activate` bool | Validates, stores under the document's `id`; with `activate` also runs it. `dropped`: set values that no longer fit (§4.7.1) |
| `cfg.activate` C | `id` | Loads the stored configuration, makes it active, discards any preview |
| `cfg.save` C | `id`?, `name`? | **Apply**: stores the running graph (as the active id, or as a new id = save as), sets it active; `dropped` as for `cfg.write` |
| `cfg.revert` C | – | Discards the preview, reloads the stored active configuration |
| `cfg.rename` C | `id`, `name`, `new_id`? | |
| `cfg.delete` C | `id` | Refused for the active one and for `default` (which can be overwritten, not removed) |

**Set values and the hardware profile (§4.7.1)**

| `cmd` | Arguments | Result |
|---|---|---|
| `values.get` | – | `{cfg, values}`: the set values of the configuration that runs |
| `values.set` C | `values` `{"<node>.<param>": value}` | Checked against the running graph first, then applied live and stored; `{values}` |
| `values.reset` C | `keys`? | Removes set values (all without `keys`); the document's values run again |
| `hw.get` | – | `{params}`: the hardware profile, `{"<type>.<param>": value}` |
| `hw.set` C | `params` (value or `null` = default) | Restarts the running configuration with the new profile; nothing changes if it does not start |

**Running graph (preview)**

| `cmd` | Arguments | Result |
|---|---|---|
| `graph.get` | – | `{x, size, crc, g, preview}` – the running graph as a configuration document |
| `graph.load` C | `x`, `dry` bool | Validate + compile + hot swap. Result `{g, problems: [...]}`; with errors nothing changes. `dry` only validates |
| `graph.param` C | `node`, `param`, `value` | Live parameter change without recompiling (or with, if structural) |
| `graph.status` | – | Per node: `state`, last error, poll period achieved, resources held |

**Live interaction**

| `cmd` | Arguments | Result |
|---|---|---|
| `sub.set` | `ports`: `"*"` or list of `node.port`, `hz`, `sys_hz`, `leds` bool, `disp` bool | `{g, map}` |
| `live.read` | `ports` | One snapshot `{g, v}` |
| `input.button` C | `btn`, `down` | Virtual press; must be refreshed within 1 s while down |
| `override.set` C | `port` (`node.port`), `value`, `ttl_ms` (≤ 5000) | Forces a port; refresh to keep |
| `override.clear` C | `port`? | Clears one or all |
| `safety.arm` C | `armed` bool | Allows motor and brush during preview |
| `safety.stop` | – | Stop latch. Accepted from any link, with or without control |
| `safety.reset` C | – | Clears the stop latch and cleared faults |

**I2C and drivers**

| `cmd` | Arguments | Result |
|---|---|---|
| `i2c.scan` | `detect` bool | `{bus: {sda, scl}, found: [{addr, mux_ch, used_by?, matches: [driver ids]}]}`; with `detect` each candidate driver's `detect` runs |
| `i2c.xfer` C | `addr`, `mux_ch`?, `w` hex?, `r` n? | `{r: hex, ms}`. Writes to 0x45 and to the mux are refused; addresses owned by a running node are refused |
| `i2c.recover` C | – | Bus reset; `{sda, scl}` |
| `drv.list` | – | `[{id, version, name, category, source: "bundled" \| "installed", in_use}]` |
| `drv.read` | `id` | `{x, size, crc}` |
| `drv.check` | `x` | Loads without registering; `{ok, problems: [{path, col?, msg}], tests: [{name, pass, msg}]}` |
| `drv.test` C | `x` or `id`, `addr`, `mux_ch`?, `params`?, `inputs`?, `polls` (1–20), `trace` bool | Runs detect, init and polls from RAM; `{detect, init: {ok, err?}, polls: [{outputs, ms}], trace: [{at, w, r, ms, err?}]}` |
| `drv.install` C | `x`, `force` bool | `{id, version, replaced}`; emits `catalog.changed` |
| `drv.remove` C | `id` | |

**Transfer**

| `cmd` | Arguments | Result |
|---|---|---|
| `xfer.put` | `size`, `crc` (CRC-32, hex) | `{x, chunk: 1024}`; the staged buffer lives 30 s after the last access |
| `xfer.data` | `x`, `o` (offset), `d` (base64 of ≤ 1024 bytes) | `{o: next}`; out-of-order offset → `bad_args` |
| `xfer.read` | `x`, `o` | `{d, o: next, done}` |
| `xfer.drop` | `x` | Frees the buffer |

A consuming command (`graph.load`, `cfg.write`, `drv.install`, `drv.check`, `drv.test`) verifies size and CRC first
and frees the buffer. At most 2 buffers exist at a time (PSRAM): an upload of at most 196 608 bytes (a code module;
each consuming command checks its own cap), a document the device offers of at most 262 144 bytes.

**Simulator only** (`caps` contains `sim`): `sim.get`, `sim.set {battery_v, ntc_c, motor: {tacho, inertia_s},
fault: "overcurrent" | "rail_3v3" | null}`, `sim.device.add {driver, addr, mux_ch}`, `sim.device.remove`,
`sim.inject {port, value | null}` (forces a sensor output, e.g. moves the fake slider), `sim.time {speed}`.

### 6.4 Error model

| `code` | Meaning |
|---|---|
| `bad_json` · `unknown_cmd` · `bad_args` | Request problems; `msg` names the field |
| `busy` | Another session has control, or a transfer slot is taken |
| `not_found` · `exists` · `in_use` | Configuration, driver, node, port |
| `too_large` · `crc` · `expired` | Transfer problems |
| `invalid_graph` | `details` = validation problems (§4.6) |
| `invalid_driver` | `details` = `{path, col?, msg}` list |
| `i2c` | `details` = `{code: nack \| bus \| timeout, addr}` |
| `refused` | Blocked by a safety rule; `msg` says which (protected address, stop latch, …) |
| `storage` | File system error or full |
| `unsupported` | Known command, not available on this build or protocol version |
| `internal` | Bug; includes a short reason, also logged |

Every error has a stable `code` for programs and an English `msg` for people. The app shows `msg` plus its own hint
for the code (`protocol/errors.ts`).

### 6.5 Versioning

- `proto` is an integer. Additive changes (new commands, new optional fields, new events) do not bump it; clients
  ignore unknown fields and events. A breaking change bumps it.
- The app supports the current and the previous `proto`. On mismatch it offers "Update firmware" (it ships a firmware)
  or says "This device has a newer firmware; update the app".
- `fw` is semver; `catalog_hash` lets the app cache the catalog per firmware and driver set.

---

## 7. Frontend architecture

### 7.1 Stack

| Concern | Choice | Licence |
|---|---|---|
| Language, build | TypeScript (strict), Vite, npm workspaces (pnpm is not installed on the build machine) | – |
| UI | React 19 | MIT |
| State | Zustand (+ Immer for graph edits) | MIT |
| Schemas | zod 4 (wire messages, App API inputs; `z.toJSONSchema` for the MCP manifest) | MIT |
| Node editor | `@xyflow/react` (React Flow 12) | MIT |
| Accessible primitives | Radix UI (tooltip, popover, dialog, select, tabs) | MIT |
| Charts | uPlot (sparklines, history) | MIT |
| Icons | Lucide, plus a few own glyphs for port types | ISC |
| Fonts | Inter, JetBrains Mono, Jost (Modern design), bundled locally | OFL |
| Styling | Plain CSS with design tokens (CSS custom properties) and CSS Modules; no utility framework | – |
| Tests | Vitest, React Testing Library, Playwright | MIT / Apache-2.0 |
| Browser flashing | `esptool-js` (Espressif) | Apache-2.0 (verified) |
| Offline | `vite-plugin-pwa` (Workbox) | MIT |
| JSON Schema checks in tools | ajv | MIT |

No three.js: the IMU cube is CSS 3D transforms. No runtime requests to third parties (fonts, CDNs, analytics).

### 7.2 Packages and the platform seam

- `@caznic/app` (`app/`) – everything shared: protocol, device client, model, state, App API, all UI. Exports
  `mountApp(root, platform)`.
- `@caznic/sim` (`sim/js/`) – the WebAssembly firmware core as a module.
- `shells/web`, `shells/desktop` – each builds a `Platform` and calls `mountApp`. A shell contains no UI.

```ts
interface Platform {
  kind: 'web' | 'desktop';
  transports: TransportProvider[];          // usb, ble, sim
  flasher: Flasher | null;                  // esptool-js or native espflash
  mcp: McpHost | null;                      // desktop only; the only visible difference
  files: { save(name: string, text: string): Promise<void>; open(accept: string): Promise<string | null> };
  prefs: { get(key: string): Promise<unknown>; set(key: string, value: unknown): Promise<void> };
}
interface TransportProvider {
  id: 'usb' | 'ble' | 'sim';
  availability(): { ok: boolean; reason?: string };        // e.g. browser without Web Serial
  pick(): Promise<Transport | null>;                       // browser chooser, or the in-app device list on desktop
  list?(): Promise<DeviceHint[]>;                          // desktop: ports / scan results for the in-app list
}
interface Transport {
  readonly info: { kind: 'usb' | 'ble' | 'sim'; label: string };
  open(): Promise<void>;  close(): Promise<void>;
  write(bytes: Uint8Array): Promise<void>;
  onData(cb: (bytes: Uint8Array) => void): void;  onClose(cb: (reason?: string) => void): void;
}
```

Transports carry **bytes only**. Framing, requests, sessions and everything above are shared TypeScript, so USB, BLE,
native and simulated links are functionally identical by construction.

| Transport | Web shell | Desktop shell |
|---|---|---|
| USB | Web Serial (`navigator.serial`, filter VID 0x303A) | Rust `serialport` behind Tauri commands |
| BLE | Web Bluetooth (`requestDevice` with the NUS service) | Rust `btleplug` |
| Simulator | `@caznic/sim` in a Web Worker | same |

Browser support of the web app (state it on the Connect screen): Web Serial and Web Bluetooth exist in Chromium-based
desktop browsers (Chrome, Edge, Opera); Web Bluetooth also in Chrome on Android. Not in Safari or Firefox (to verify
at M12; treat as unsupported unless feature detection says otherwise). Both need HTTPS. Unsupported browsers see the
simulator and a pointer to the desktop app.

**One unavoidable difference** between the shells besides MCP: in the browser, picking a port or BLE device opens the
browser's own chooser (a user gesture is required by the APIs); the desktop app shows its own list in the same place.

### 7.3 Device client and session

- `client.ts`: `request(cmd, args, {timeoutMs})` → typed result or `DeviceError`; id allocation; in-flight limit 4;
  heartbeat; emits typed events; byte counters.
- `session.ts` on connect: `hello` → compatibility check → catalog (cached by `catalog_hash`) → `cfg.list` →
  `graph.get` → `sub.set("*")` → ready. Reconnects automatically for 10 s after an unexpected close (BLE), then shows
  the disconnected state while keeping the last graph on screen (read-only).
- `transfer.ts`: upload / download with CRC-32, retry of a chunk on timeout.

### 7.4 State

One Zustand store with slices; components subscribe with selectors.

| Slice | Content |
|---|---|
| `connection` | status (`idle`, `connecting`, `ready`, `lost`), transport info, errors |
| `device` | hello data, settings, `sys` frame, safety state |
| `catalog` | node type descriptors by type; driver list |
| `configs` | stored configurations (metadata), active id |
| `graph` | the **working graph** (what the editor shows and the device previews), problems, dirty flag, generation, node status |
| `ui` | tab, selection, simple/expert, theme, design, panels |
| `activity` | command log (who, what, result) for the activity feed |

High-rate data stays **outside** React state: `live.ts` keeps the latest value and a ring buffer (60 s) per port and
notifies subscribers at most once per animation frame; widgets and port labels use `useLiveValue(port)`.

Graph edits are pure functions in `model/graph.ts` (add node, remove, connect, set param, …) applied through the App
API; each produces an undo entry. After every edit the working graph is validated locally and, if a device is
connected and local validation has no errors, sent as a preview: parameter changes with `graph.param` immediately
(throttled to 20 Hz while dragging), structural changes with `graph.load` debounced by 150 ms. The device's answer
(problems, generation) is merged into the `graph` slice.

**Nothing is lost on a reload.** Everything the person sets or does is kept through `platform.prefs` (localStorage on
the web, the app's store file on the desktop):

| Kept | Where | Comes back |
|---|---|---|
| Simple/Expert, theme, design, follow AI | the `ui.set_*` commands | before the first render (no flicker) |
| Last device | `connection.connect` | the Connect screen offers it again |
| Tab | `state/workspace.ts` | after connecting, the tab the person was on |
| Editor view (pan, zoom) per configuration | `state/workspace.ts` (the last 24) | when the canvas opens that configuration |
| Unsaved graph edits per device and configuration | `device/drafts.ts` | when that configuration is loaded again |

A draft is written 300 ms after an edit and at once when the page is hidden or unloaded. It comes back when the
connection handshake or a switch of configurations loads the configuration it belongs to, as "not on the device yet"
(like after a reconnect): the device keeps running the stored version until Send, Revert drops the edits, Apply stores
them. If the stored version changed meanwhile the note says so. A draft ends when the edits are stored (Apply), dropped
(Revert, undo back to the stored version) or left behind (switching with Discard, saving under a new id).

### 7.5 App API – the single command registry

**Decision: accepted as proposed.** The React app owns state and the device connection; one typed registry is the only
way to change anything; the UI and the MCP bridge are both clients of it.

```ts
defineCommand({
  name: 'graph.connect',                       // MCP tool name: graph_connect
  title: 'Connect two ports',
  description: 'Creates a link from an output port to an input port of the working graph.',
  input: z.object({ from: PortRef, to: PortRef }),
  output: GraphEditResult,                      // problems, changed ids
  needs: 'none',                                // 'none' | 'device' | 'control'
  mcp: true,
  run: async (ctx, input) => { /* uses model + device session, never the DOM */ },
});
api.execute('graph.connect', input, { source: 'ui' | 'mcp' });
```

`execute` validates the input, appends to the activity log, runs commands one at a time (a queue keeps UI and device
coherent), and returns a typed result or an `AppError {code, message, hint}`. UI components call typed wrappers
(`api.graph.connect(...)`). An ESLint rule forbids importing store setters outside `api/commands/`.

Arguments for: one source of truth; the user sees an LLM's work with no extra code because it is the same state;
web and desktop are identical; undo/redo covers LLM edits; the device client exists once (the web shell needs it in
TypeScript anyway); no state synchronisation protocol between Rust and the webview; the MCP tool list is generated,
so it cannot drift from what the UI can do.

Arguments against, and why they do not win: (1) MCP only works while the app window exists — acceptable, watching is
the point; headless use is covered by `caznic-tool`. (2) Webviews throttle timers in hidden windows — the desktop
shell disables background throttling for its window (Tauri `backgroundThrottling`, to verify at M13) and heartbeats
are driven from Rust if needed. (3) Serial bytes cross the IPC boundary — tens of kB/s, negligible. (4) A tool call
costs one IPC round trip — milliseconds.

The alternative (Rust owns device and state, the webview is a view) would duplicate client, model and validation in
two languages, because the web shell cannot run Rust-side state.

### 7.6 Node editor

`@xyflow/react` provides pan/zoom, selection, dragging, connection dragging, minimap. Everything visible is ours:
custom node component, custom edge, custom connection line, own controls; the library's default stylesheet is not
loaded beyond its structural base, all colours come from tokens (§9). The store is the source of truth; React Flow
runs in controlled mode (`nodes`, `edges` derived from the working graph by a memoised selector). Interaction design:
§9.6.

### 7.7 Dashboard, board view, Settings

- **Widgets** are a registry `widgets/<kind>.tsx`: `{kind, size, component}`. `dashboard/derive.ts` turns the working
  graph + catalog into a list of cards: one per input/output node, using the descriptor's `dashboard` block or the
  per-port `widget` hints; native nodes carry the same hints as drivers (battery → battery card, motor → gauge,
  LED strip → pixel preview from the `led` mirror, button → pressable hardware button). No widget is hard-wired to a
  node type, so a new driver gets a dashboard card for free.
- **Board view** reuses the proven assets, copied into `app/src/ui/dashboard/board/`: `board-top.webp` (KiCad render
  cropped to the 68 × 90 mm outline), `geometry.ts` (part rectangles in mm) and the connector pinouts, translated to
  English with a `simple` and an `expert` text per pin. The image is an SVG `<image>` in a `viewBox="0 0 68 90"`;
  hotspots, state rings and LED glow are SVG on top. A resource → connector table links nodes to places:
  `motor` → J20 + J61, `brush` → J22, `led:*` → J60, `btn:*` → J50–J52 and SW50–SW52, `ntc` → J53, `battery` → J10,
  `i2c:*` → J62–J65 (the four Qwiic ports are one bus; hovering any lists all devices), USB → J1.
- **Settings** (proposal §5.3) has five sections, a list on the left (chips on a phone) and one search over all rows:
  *Use* (the configuration's pinned settings with a configuration switcher), *My vacuum* (the hardware profile, by
  node type, plus the Qwiic modules found), *Safety* (protection limits; read-only in Simple, Expert asks before a
  limit protects less than the default), *Device* (name, Bluetooth in plain words, sleep, firmware, configurations,
  log, factory reset) and *App* (mode, design, theme; follow AI and AI access on the desktop, which has an AI
  connection). *Use* is derived, not designed per configuration: `model/settings.ts` maps the `settings` pins to fields
  using each parameter's descriptor, grouped by node. A change there is a set value (`settings.set` → `values.set`),
  applied at once, stored a second later (§4.7.1) and never in the configuration; firmware without `values` in its caps
  gets the older behaviour (the change edits the working graph). Every row has a scope line ("For “Default”", "Every
  configuration") and Reset when changed; a setting pinned only in the unsaved changes reads *Apply first* instead and
  waits for Apply. Offline the device sections show the last known values, read-only. The dashboard shows the same
  settings as a card.
- **The inspector** shows a pinned parameter with a set value as "Default · set in Settings: …" with *Use as default*
  (copies it into the configuration for Apply) and *Reset*. A hardware parameter edits My vacuum
  (`hardware.set`); in Expert mode *Only here* makes it an override of this configuration.
- **The catalog index carries the hardware profile** (`CatalogIndex.hardware`): it is the default of hardware
  parameters everywhere (resources, validation, Settings, stripping defaults), as on the device.

### 7.8 Flashing from the browser

- The site ships the firmware as `firmware/manifest.json` plus the images under `firmware/<version>/`
  (`{version, chip: "esp32s3", layouts: [{flashMb, parts: [{file, offset, size, sha256}]}]}`, largest layout first,
  written by `tools/copy-firmware.mjs` from the ESP-IDF build's `flasher_args.json`): per layout `<n>mb/bootloader.bin`
  0x0 and `<n>mb/partition-table.bin` 0x8000, shared `ota_data_initial.bin` 0xf000 and `caznicos.bin` 0x20000
  (§3.6). Flashers load and check every image of every layout before touching the chip, and refuse an image whose
  SHA-256 differs from the manifest. A manifest without layouts counts as no firmware.
- Flow (the same component drives the native flasher on desktop): pick port → detect chip (must be ESP32-S3 with 8 MB
  of octal PSRAM, §3.6, read from eFuse) and its flash size (picks the layout; the progress line says "8 MB flash") →
  choose *Update* (keeps configurations) or *Erase everything* → write with progress → reset → connect automatically.
- `esptool-js` works over Web Serial in Chromium browsers and has a reset strategy for USB-Serial-JTAG (verified in its
  documentation). End-to-end flashing of this board from the browser is **to verify** on hardware; the flow therefore
  always offers the manual fallback with a picture: hold BOOT, press RESET, release BOOT, pick the port again.
- "Blank or other ESP32": only an ESP32-S3 with 8 MB of octal PSRAM and ≥ 4 MB flash whose size can be read is
  accepted; anything else gets a clear refusal ("CaznicOS needs at least 4 MB of flash; this board has 2 MB.", "This
  board has no 8 MB PSRAM. CaznicOS needs an ESP32-S3 module with 8 MB of octal PSRAM, such as N8R8 or N16R8."). The
  PSRAM is the one in the chip's package as eFuse records it (`PSRAM_CAP` = 8 MB, esptool's "Embedded PSRAM 8MB"):
  N8 (none) and R2 modules (2 MB quad) are refused, and so is PSRAM outside the package, which eFuse does not record.

### 7.9 Simulator

`@caznic/sim` is the firmware core compiled to WebAssembly with `sim/port_host` as its HAL.

- Interface: `sim_init(fs_root)` (boots `sim_device` with storage below `fs_root`), `sim_step(ms)` (advances virtual
  time in 5 ms slots: plant, safety, control, sense, io, link in the same order and ratios as the tasks), `sim_rx(n)` (the
  first `n` bytes of the shared RX buffer), `sim_speed()` (the `sim.time` factor), `sim_stop()`; TX bytes reach
  JavaScript through `Module.onTx`. `WorkerSimTransport` runs it in a Web Worker on a 10 ms timer (virtual time
  follows the clock times the speed, with the catch-up rule of `caznic-tool run`) and is a normal `Transport`; both
  shells offer it as `simProvider()`. `@caznic/sim/node` runs it in-process with manual time (`advance(ms)`) or a
  real-time timer, for deterministic package tests and for the app's integration tests (§10.2).
- The build is not checked in: `tools/ensure-sim.mjs` rebuilds it before `dev`, `build` and `test` when the core,
  the host port, the drivers or the default configuration are newer (`npm run sim:build` forces it).
- **Plant model** (`plant.c`): battery voltage with sag under load; motor: first-order lag from signal level to rpm
  (time constant and maximum rpm settable), tacho edges derived from rpm, current ≈ k·level², coast-down; NTC and chip
  temperature rising with motor power; fault injection (over-current, rail fault).
- **Fake I2C** (`fake_i2c.c`): an INA237 register model fed by the plant; Qwiic devices added with
  `sim.device.add` answer from the driver's own test vectors (init transcript once, poll transcript in a loop,
  unknown writes acknowledged), so the real interpreter runs real byte sequences. To make sensors move,
  `sim.inject` overrides a driver output after the poll (the fake slider follows a UI slider).
- Storage is IDBFS (`autoPersist`, plus a save when the connection closes), so a simulated device keeps its
  configurations and installed drivers across reloads.
- The Connect screen offers the simulator as "Try without a device"; when connected to it, the Device panel shows a
  *Simulator* section (battery, temperature, attached Qwiic devices, fault buttons).
- The native build of the same code is `caznic-tool run` (protocol on stdio or a TCP port) for debugging and for
  Rust transport tests.

### 7.10 Static build for caznic.xyz

`shells/web` builds to plain static files (relative base path), installable as a PWA; the service worker precaches
the app, fonts, the WASM simulator and the firmware binaries, so the site works offline after the first visit.
Hosting needs only HTTPS (secure context for Web Serial and Web Bluetooth). A `CNAME`/deploy job is prepared in
`app.yml` but disabled until the owner decides where the site lives (Q5).

---

## 8. Desktop app (Tauri v2)

### 8.1 What webviews can do (verification result)

| Webview | Web Serial | Web Bluetooth | Source |
|---|---|---|---|
| WKWebView (macOS) | no | no | WebKit implements neither API (also absent from Safari). Well established. |
| WebView2 (Windows) | not dependable | not dependable | Chromium-based, but no Microsoft statement of support was found while planning; an open WebView2 feedback item (#4720) asks for serial-port permission policies, and there is no built-in device chooser to rely on. **Not confirmed either way.** |

Decision, independent of the open point: **native Rust transports on both platforms**, behind the `Transport`
interface. The React code is identical; the desktop app behaves the same on macOS and Windows.

### 8.2 Rust structure and dependencies

| Crate | Use | Licence |
|---|---|---|
| `tauri` 2, plugins `dialog`, `store`, `opener`, `single-instance` | Shell, file dialogs, preferences, opening links, one instance | MIT / Apache-2.0 |
| `serialport` 4 | USB serial | MPL-2.0 (file-level copyleft; fine as an unmodified dependency) |
| `btleplug` | BLE central on macOS (CoreBluetooth) and Windows (WinRT) | MIT / Apache-2.0 / BSD-3 (to verify at M13) |
| `espflash` 4 (library, `default-features = false`) | Flashing | MIT / Apache-2.0 (verified; current 4.7.0) |
| `rmcp` 3 (`server`, `transport-streamable-http-server`) + `axum`, `tokio` | MCP server | Official Rust SDK of the Model Context Protocol (current 3.12.1 verified; licence to verify at M14) |

Modules as in §2. Commands exposed to the webview:

| Command | Purpose |
|---|---|
| `transport_list(kind)` | Serial ports (filtered to VID 0x303A first) or a 4 s BLE scan for the NUS service |
| `transport_open(kind, id, on_data: Channel<Vec<u8>>)` | Opens; RX bytes are batched (≤ 5 ms) into the channel |
| `transport_write(bytes)` · `transport_close()` | |
| `flash_start(port, erase, on_progress: Channel)` | `espflash::Flasher::connect` → `write_bins_to_flash` with a `ProgressCallbacks` implementation → reset |
| `mcp_set_manifest(tools)` · `mcp_result(call_id, result)` · `mcp_status()` | Bridge (§8.3) |
| `mcp_install(client)` | Returns snippet + deep link; with `write: true` edits a client's config file after confirmation |

macOS needs `NSBluetoothAlwaysUsageDescription` in `Info.plist`. Capabilities are minimal: no shell, no arbitrary
file system access (dialogs only, plus the app's own data directory for the driver library).

### 8.3 MCP server and bridge

```
MCP client ──HTTP (streamable)──▶ rmcp server (127.0.0.1:47821/mcp)
                                        │ call_tool(name, args)
                                        ▼
                                   mcp/bridge.rs ──event "mcp:call" {call_id, name, args}──▶ webview
                                        ▲                                                  │ api.execute(name, args, {source:'mcp'})
                                        └──────────── invoke mcp_result(call_id, result) ◀─┘
```

- The server implements `ServerHandler` by hand (`list_tools` from the manifest, `call_tool` → bridge) instead of the
  `#[tool]` macros, because the tool list is **generated from the App API registry** at runtime: on start, and whenever
  it changes, the webview sends `[{name, title, description, inputSchema, annotations}]`. (M14: works with `rmcp` 3.12.
  The list is fixed for an app version, so `tools.listChanged` is not announced; `tools/list` waits up to 5 s for a
  window that is still starting.)
- A call waits on a oneshot channel with a timeout (30 s; 180 s for `firmware_flash`, `drivers_build`, `drivers_test`
  and `drivers_install`). If the webview is not ready the call fails with a clear message. A call that timed out is
  cancelled by its id ("mcp:cancel"): the webview drops it if it still waits in the command queue, or withdraws the
  question it waits on, so it never runs later. Results are returned as `structuredContent` plus the same JSON as
  text; failures set `isError` and carry `{code, message, hint}`.
- **Network exposure**: binds to `127.0.0.1` only; validates the `Origin` and `Host` headers (DNS-rebinding
  protection required by the MCP transport specification); default port 47821, next free port if taken, shown in the
  UI. Optional bearer token (Q7).
- **Visibility**: every MCP call appears in the activity feed with the command's title, a one-line summary and, if it
  failed, the error (a no to a question shows as cancelled, not failed); changed nodes flash once; a header chip shows
  "AI connected" and pulses on activity; with *Follow AI* on (default), the UI switches to the tab the call affects.
  The STOP button always wins.
- The server `instructions` tell a model how to work: read `device_status` and `graph_get` first, edit with small
  graph commands, check `problems` after each edit, read live values to verify, and ask the user before `configs_save`
  if they did not request persistence.
- `mcp-stdio` sub-command of the app binary: a stdio ↔ HTTP proxy for clients that can only launch local commands
  (Claude Desktop). It starts the app if it is not running, in the background (`--background`: no window, no Dock
  icon); opening the app by hand shows it. When the app quits or restarts while the client stays
  connected, a request that found nobody at the address or a server that does not know the session (404) has not run:
  the proxy reads the address again (starting the app when it is closed), replays the client's `initialize` and
  `notifications/initialized` for a new session and sends the request once more. A request whose connection broke
  while it ran is not repeated.

### 8.4 MCP tool list

All tools are App API commands (dots become underscores). "Device" = needs a connected device.

| Tool | Purpose | Inputs |
|---|---|---|
| `app_status` | App version, shell, connection state, active tab, simple/expert | – |
| `ui_navigate` | Show a tab or panel to the user | `tab`: dashboard \| configuration \| settings; `panel`? |
| `ui_select` | Select and centre nodes in the editor | `nodes` |
| `connection_list` | Devices that can be connected | `transport`: usb \| ble \| sim |
| `connection_connect` | Connect | `transport`, `device`? (id from the list) |
| `connection_disconnect` | Disconnect | – |
| `connection_take_control` | Take control back after another app took it (the app is view-only meanwhile) | – |
| `device_status` | Name, firmware, safety state, motor state, rails, battery, temperatures, active configuration, preview flag | – |
| `device_get_settings` · `device_set_settings` | Device settings: name, protection limits, sleep, Bluetooth mode. Turning Bluetooth off over a Bluetooth link asks the user, so does a limit past its default; limits change only in Expert mode | subset of settings |
| `device_stop` · `device_reset_stop` | Stop latch | – |
| `device_arm_outputs` | Allow motor, brush and actuator modules (relays, servos) during a preview. Asks the user first, every time, when actuators or modules that send commands are in the running graph; a preview that adds one drops the arm | `armed` |
| `device_reboot` | Reboot | `mode`: normal \| safe |
| `device_log` | Recent device log and events | `n`, `since`? |
| `catalog_list` | Node types: type, name, category, summary | `category`?, `query`? |
| `catalog_get` | Full descriptor(s): ports, parameters with ranges and info | `types` |
| `configs_list` | Stored configurations and the active one | – |
| `configs_new` | Start a new working configuration under a new id, empty or a copy of the current one; Apply stores it | `name`, `copy`? |
| `configs_get` | A stored configuration as JSON | `id` |
| `configs_activate` | Switch the device to a stored configuration; asks the user first when unsaved edits would be lost | `id` |
| `configs_save` | Apply: store the working graph. Replacing another stored configuration asks the user | `id`?, `name`? (new id = save as) |
| `configs_revert` | Drop the preview | – |
| `configs_rename` · `configs_delete` · `configs_duplicate` | Manage | `id`, … |
| `configs_import` | Store a configuration given as JSON | `json`, `activate`? |
| `graph_get` | Working graph, problems, node states | `include_ui`? |
| `graph_set` | Replace the whole working graph | `json` |
| `graph_add_node` | Add a node | `type`, `id`?, `params`?, `label`?, `near`? |
| `graph_insert_between` | Put a new node into an existing link (from → node → to), using its first fitting input and output | `type`, `from`, `to`, `params`? |
| `graph_insert_node` | Put an existing node into a link (a node dropped onto a wire); optionally move it | `node`, `from`, `to`, `x`?, `y`? |
| `graph_remove_nodes` | Remove nodes and their links | `nodes` |
| `graph_duplicate_nodes` | Copy nodes with their parameters and the links between them; the copies get new ids and are selected | `nodes` |
| `graph_set_params` | Set parameters of a node | `node`, `params` |
| `graph_connect` · `graph_disconnect` | Link / unlink two ports | `from`, `to` |
| `graph_rename_node` | Change id and/or label | `node`, `id`?, `label`? |
| `graph_rename_config` | Name (and optionally id and note) of the working configuration; stored with `configs_save` | `name`, `id`?, `note`? |
| `graph_layout` | Tidy the canvas automatically | `nodes`? |
| `graph_pin_settings` | Choose which parameters appear in the Settings tab | `settings` list |
| `graph_set_menu` | Turn the device menu (PLUS + MINUS held 2 s) on or off and choose the display it opens on | `on`, `display`? (default: the first display) |
| `graph_validate` | Validate the working graph (local + device); `device_behind` says the device runs an older graph | – |
| `graph_send` | Send the whole working graph to the device (after a reconnect, or when `device_behind`) | – |
| `graph_undo` · `graph_redo` | History | – |
| `settings_get` · `settings_set` | Read the settings with their set values / change them as set values (stored on the device at once, never in the configuration) | `values` |
| `settings_reset` · `settings_use_as_default` | Remove set values / copy them into the working configuration for Apply | `keys`? |
| `hardware_get` · `hardware_set` | Read / change My vacuum, the hardware facts every configuration uses | `values` (`null` = default) |
| `live_read` | Current values of ports | `ports`? (default all) |
| `live_watch` | Sample ports for a while; returns min, max, mean, last, up to 50 samples | `ports`, `duration_ms` (≤ 10 000), `hz`? |
| `live_press_button` | Virtual button press | `button`, `duration_ms` |
| `live_override` · `live_clear_overrides` | Force a port value for a limited time | `port`, `value`, `duration_ms` |
| `i2c_scan` | Addresses on the bus and matching drivers | `detect`? |
| `i2c_transfer` | Raw write / read to a free address | `addr`, `write`? hex, `read`? n, `mux_ch`? |
| `i2c_recover` | Clock a stuck bus free; reports whether SDA and SCL are high again | – |
| `spi_transfer` | Raw SPI transaction on J40 to a free chip select | `cs`?, `write`? hex, `read`? n, `duplex`?, `hz`?, `mode`?, `dc`? |
| `uart_transfer` | Raw send / receive on the J40 UART when no module holds it | `baud`, `format`?, `rs485`?, `send`? hex, `receive`? n, `until`?, `timeout_ms`?, `flush`? |
| `drivers_guide` | Driver format reference, examples, JSON Schema; section `code`: custom blocks in C (M23) | `section`? |
| `drivers_list` · `drivers_get` | Installed and bundled drivers; one driver's JSON (a code package also its module's hash and size, and its sources when the app's library has exactly that build) | `id` |
| `drivers_build` | Compile a code package to WebAssembly and keep it in the app's library as a bundle; returns the compiler's diagnostics. Desktop app only (M23) | `files` or `id` |
| `drivers_validate` | Check a driver and run its test vectors (no device needed; a code package needs a device or the simulator) | `json`, `bundle` or `id` |
| `drivers_test` | Run a driver from RAM on the device with a bus trace. An actuator asks the user first | `json`, `bundle` or `id`, `addr` (I2C), `mux_ch`?, `cs`? (J40 SPI), `params`?, `inputs`?, `polls`?, `as_test_vector`? |
| `drivers_install` · `drivers_remove` | Install on the device and in the local library; remove. Installing a code package, or a driver that moves or commands something, asks the user | `json`, `bundle` or `id` / `id` |
| `firmware_info` | Firmware bundled with the app vs. on the device | – |
| `firmware_flash` | Flash the bundled firmware. Asks the user to confirm in the app | `port`, `erase`? |
| `simulator_get` | Simulator only: battery, temperature, motor model, fault and the attached fake modules (Qwiic, J40 SPI and UART) | – |
| `simulator_set` | Simulator only: plant values, fake devices, injected values, faults | see `sim.*` |

No MCP resources: everything an AI needs is a tool (`drivers_guide` with section "schema", `catalog_get`, `graph_get`),
and tools work in every client, while resource support varies.

### 8.5 Connecting AI clients

The AI access panel (Connect screen and Settings › App) shows the address and one row per client: what the client already has under the name
`caznicos` (Connected · Needs update · Name in use, read from its own settings file), **Copy** and, where the client
has an official way to add a server, **Connect**. Every client gets the same stdio entry, this app's binary with
`mcp-stdio` (§8.3), so nothing in any client depends on the port, and a closed app is started on demand. A debug build
uses `caznicos-dev`.

| Client | Connect |
|---|---|
| Claude Desktop | Claude extension (`.mcpb`, manifest 0.3, server type `binary`), opened with Claude's own install dialog; version above the installed one |
| Claude Code · Codex · Gemini CLI | The tool's own `mcp remove` (for an entry it has) and `mcp add`; tools found via the login shell, install folders and the copies inside ChatGPT and Claude Desktop. A foreign entry of the same name is replaced only after asking. |
| Cursor · VS Code · LM Studio | Install link the client confirms (`cursor://…/mcp/install`, `vscode:mcp/install`, `lmstudio://add_mcp`) |
| Goose · Windsurf · OpenCode | Config snippet (Goose's links only start npx, uvx, jbang, goosed or docker; the others have no link) |

The exact commands, links and where each was checked are in docs/MCP.md and `mcp/install.rs` (`VERIFIED_ON`).

### 8.6 Native flashing

`flash.rs` embeds the same `manifest.json` and binaries as the web shell (`tools/copy-firmware.mjs` feeds both). The desktop build runs `tools/ensure-firmware.mjs` first, so a local build always carries the firmware just built; an app built without any firmware says so in its install dialog instead of greying out Install.
`espflash` handles reset into the bootloader over USB-Serial-JTAG; the UI flow and fallback instructions are shared
with the web shell (§7.8).

### 8.7 Packaging

- macOS: universal binary (arm64 + x86_64), `.dmg`, hardened runtime; signed ad hoc (`signingIdentity` "-"), so a
  downloaded copy is not reported as damaged but has to be allowed once in System Settings → Privacy & Security. Opening
  without a warning needs an Apple Developer ID and notarisation (Q6); `APPLE_SIGNING_IDENTITY` overrides the identity.
- Windows: x64 NSIS installer with the WebView2 bootstrapper; code signing optional (SmartScreen warning without it).
- Version = firmware version = app version (one number for the whole project, from the root `package.json`).

### 8.8 CI

GitHub Actions; workflows live in the repository root `.github/workflows/` and are path-filtered to
`Firmware/CaznicOS/**` (the tree in §2 lists them where they logically belong).

| Workflow | Jobs |
|---|---|
| `core.yml` | Host build with warnings as errors, Unity tests, sanitizers (ASan + UBSan), `check-drivers`, `check-configs`, catalog generation is up to date, WASM build (artifact) |
| `firmware.yml` | `espressif/idf:v6.0.1` container: `idf.py build`, size report, firmware binaries + manifest (artifact) |
| `app.yml` | npm ci, ESLint, `tsc`, Vitest, Playwright against the simulator (Chromium), web build (artifact, optional deploy) |
| `desktop.yml` | `cargo fmt`, `clippy`, `cargo test`, `tauri build` on macOS and Windows (artifacts) |
| `release.yml` | On a tag `caznicos-v<version>` (must match `package.json`): firmware, simulator, web zip, firmware zip, desktop installers, one GitHub release; started by hand it builds the same files as artifacts only |

---

## 9. Design system and UX specification

Guiding question: how would Teenage Engineering build this tool? An instrument, not a dashboard: a calm light
surface, one loud colour used sparingly, large exact numerals, small uppercase labels, hard edges, physical-feeling
controls, and nothing on screen that does not do or say something.

### 9.1 Principles (in priority order)

1. **Usability first.** Every screen answers one question: Dashboard – "what is it doing?", Configuration – "why does
   it do that?", Settings – "how do I tune it?". Anything that answers a different question lives elsewhere.
2. **Same place, always.** The header never changes: connection, configuration, Apply, STOP sit at the same pixels on
   every tab and in both shells.
3. **Show state, not chrome.** Live values appear where the thing is: on the port, on the connector, on the control.
4. **No flavour text.** Labels are nouns, buttons are verbs, help is in "i" bubbles. No welcome copy, no taglines, no
   empty-state essays: one line and one action.
5. **Progressive disclosure.** Simple mode shows function; Expert adds the electrical and developer layer. Nothing
   moves between the modes; Expert only adds.
6. **Safe by default, obvious when live.** Outputs that move things are disarmed during preview and say so.

### 9.2 Light / dark, Classic / Modern

**Light is the default** (off-white instrument panel, the TE look). A dark theme ships as well because the token
system makes it nearly free and workshops are often dim; it follows the system setting on first start. All colours go
through tokens; no component contains a literal colour.

Two **designs** share every component and differ only in tokens:

- **Classic** (default): the instrument panel described here. Hard 1 px lines in the strongest neutral, 2 px radii,
  mono uppercase labels, orange accent.
- **Modern**: the caznic.xyz look. Thin low-contrast lines, depth from soft shadows, 8 px radii for controls and 14 px
  for cards and floating layers, Jost for text and labels (values stay JetBrains Mono, tabular), and the caznic purple
  as accent: `hsl(259 48% 52%)` in light (a step darker than the site's neon so white text on it reads), the neon
  `hsl(259 52% 64%)` with dark text in dark. The primary button glows faintly.

Both choices sit behind the palette button in the footer ("Appearance") and are stored. `<html data-design
data-theme>` selects the token set; tokens.css has one block per combination.

### 9.3 Tokens

| Token | Light | Dark | Use |
|---|---|---|---|
| `--bg` | `#ECECE7` | `#101010` | App background (panel) |
| `--surface` | `#F5F5F1` | `#181817` | Cards, nodes, side panels |
| `--raised` | `#FFFFFF` | `#20201F` | Inputs, popovers |
| `--line` | `#D2D2CB` | `#30302D` | Hairlines, grid |
| `--line-strong` | `#111111` | `#EDEDE8` | Emphasised borders, selected |
| `--text` | `#111111` | `#EDEDE8` | Primary text and numerals |
| `--text-muted` | `#6E6E68` | `#8C8C85` | Labels, units |
| `--accent` | `#FF4F00` | `#FF5A14` | The one loud colour: primary action, selection, "live" |
| `--ok` | `#1F9D55` | `#35C46F` | Running, connected, valid |
| `--warn` | `#D99A00` | `#F0B429` | Preview unsaved, warnings |
| `--error` | `#E0261C` | `#FF5247` | Faults, STOP, invalid |
| `--port-num` | `#111111` | `#EDEDE8` | Number ports and wires |
| `--port-bool` | `#2F6BFF` | `#5C8DFF` | Bool ports and wires |
| `--port-color` | `#D6337F` | `#F0569C` | Color ports and wires |
| `--port-text` | `#1F9D55` | `#35C46F` | Text ports and wires |

The strongest neutral plays several roles in Classic; each has its own token so Modern can soften it alone:

| Role token | Classic | Modern | Use |
|---|---|---|---|
| `--rule` | `--line-strong` | `--line` | structural lines (under the header, above the controls bar) |
| `--frame` | `--line-strong` | `--line` | outline of floating layers, framed tiles, node header stripe |
| `--focus-line` | `--line-strong` | `--accent` | a control's border on hover and focus |
| `--ink`, `--ink-text` | `--line-strong`, `--bg` | `--accent`, `--accent-ink` | "on" and "chosen" fills (segment, toggle, slider, meters) and what sits on them |
| `--font-label` | JetBrains Mono | Jost | labels, segments, tabs, badges |
| `--radius`, `--radius-l` | 2 px, 2 px | 8 px, 14 px | controls; cards, menus, dialogs |
| `--shadow-card`, `--glow` | none | soft | cards and hardware buttons; the primary button |

Accent is reserved. A screen normally shows it in at most two places (the primary action and the current selection).
Status colours are never used decoratively. Port type is always encoded by colour **and** shape (num ●, bool ◆,
color ■, text ▬) for colour-blind users.

**Typography**

| Role | Font | Size / line | Style |
|---|---|---|---|
| Label | JetBrains Mono | 10.5 / 14 | UPPERCASE, letter-spacing 0.08em, `--text-muted` |
| Body, controls | Inter | 13 / 18 | regular; 500 for buttons |
| Value | JetBrains Mono | 13 / 18 | tabular numerals, unit in `--text-muted` after a thin space |
| Readout M / L / XL | JetBrains Mono | 20 / 32 / 56 | weight 300, tabular; dashboard and header numbers |
| Title | Inter | 15 / 20 | 600; panel and dialog titles only |

Numbers never change width while updating (tabular figures, fixed decimals from the port descriptor).

**Grid and shape**: 4 px base unit; spacing steps 4, 8, 12, 16, 24, 32. Radius 2 px (controls, cards, nodes); pills
only for the link chip and toggles. 1 px hairlines; no shadows except one for floating layers
(`0 8px 24px rgb(0 0 0 / 0.12)`). Control height 28 px, compact 24 px. Minimum pointer target 28 × 28 px. The editor
canvas has a dot grid (16 px) and snaps nodes to 8 px.

**Iconography**: Lucide, 16 px, stroke 1.5, always `currentColor`, used only where an icon is faster to read than a
word (connect kinds, add, delete, undo, info, warning). Tabs and primary buttons are text. One custom glyph per port
type and per palette category.

**Motion**: 120 ms ease-out for hover, press and panel transitions; values update instantly; bars and gauges
interpolate over 80 ms; a wire that carries a changing value shows a faint moving dash only in Expert mode;
`prefers-reduced-motion` disables all non-essential motion. Nothing bounces.

### 9.4 Component inventory

| Component | Notes |
|---|---|
| `Button` | Variants: primary (accent fill, one per view), default (line), quiet (text), danger. Sizes M, S |
| `StopButton` | Always in the header, red outline, fills on hover, label `STOP`; when latched: solid red `STOPPED · RESET` |
| `Segmented` | 2–5 options; used for Simple/Expert, enum parameters with ≤ 4 options, effect pickers |
| `Toggle` | Physical-looking switch; label left, state right |
| `NumberField` | Value + unit; drag horizontally to scrub, arrows step, double-click to type; shows range on focus |
| `Slider` | Thin track, square thumb; always paired with a `NumberField` |
| `Select`, `ColorField`, `TextField`, `ListField` | `ListField` edits `num_list` as chips (speed levels) |
| `Field` | Label + control + optional `InfoDot`; the only way parameters are laid out |
| `InfoDot` | The "i" bubble: 14 px circle, opens a tooltip (hover/focus) with ≤ 2 sentences from the descriptor's `info` |
| `Tooltip`, `Popover`, `Dialog`, `Drawer`, `Toast` | Radix-based; dialogs only for destructive confirmation and flashing |
| `Tabs` | Text tabs with an accent underline |
| `Badge` | `PREVIEW`, `SAFE MODE`, `SIM`, `EXPERT`, node states |
| `Readout` | Label + big numeral + unit + optional sparkline |
| `Meter`, `Gauge`, `Thermo`, `BatteryBar` | Dashboard widget primitives |
| `LinkChip` | Transport icon, device name, signal/quality dot; click opens the Device panel |
| `ConfigSwitcher` | Dropdown of stored configurations with one-click switch, plus New, Duplicate, Import, Export |
| `ActivityFeed` | Collapsible strip at the bottom: commands by source (YOU / AI / DEVICE), result, time |
| `NodeView`, `Port`, `Wire`, `Palette`, `Inspector`, `ProblemsBar` | Editor |
| `BoardView`, `ConnectorCard`, `HardwareButton`, `StripPreview`, `ImuCube`, `DisplayMirror` | Dashboard |
| `EmptyState` | One line + one button |

### 9.5 Screens

**Frame (all tabs)**

```
┌────────────────────────────────────────────────────────────────────────────────────────────────────┐
│ CAZNIC OS   DASHBOARD  CONFIGURATION  SETTINGS        [Default ▾] ●PREVIEW  [REVERT] [APPLY]          │
│                                                        24.1 V ▮▮▮▯ 78 %   ● USB Caznic-44A6   [ STOP ] │
├────────────────────────────────────────────────────────────────────────────────────────────────────┤
│                                           tab content                                                │
├────────────────────────────────────────────────────────────────────────────────────────────────────┤
│ ACTIVITY ▸ AI  graph_connect speed.value → leds.level  ok        SIMPLE|EXPERT   ◐ look    v1.0.0     │
└────────────────────────────────────────────────────────────────────────────────────────────────────┘
```

Header, left to right in order of permanence: product, tabs, then the configuration group (switcher, preview badge,
Revert, Apply — Apply is the single accent button and is enabled only when the working graph differs from the stored
one and has no errors), then device state (battery, link chip), then STOP at the far right edge. On the desktop
shell an `AI` chip appears left of the link chip when an MCP client is connected. The footer holds the activity
strip, the Simple/Expert switch, the appearance (design and theme) and version.

**Connect**

```
┌────────────────────────────────────────────────────────────────────────────┐
│                                CAZNIC OS                                    │
│                                                                              │
│   ┌──────────────┐   ┌──────────────┐   ┌──────────────┐                     │
│   │     USB      │   │  BLUETOOTH   │   │    FLASH     │                     │
│   │   Connect    │   │   Connect    │   │   firmware   │                     │
│   └──────────────┘   └──────────────┘   └──────────────┘                     │
│   Try without a device                                                        │
│                                                                              │
│   ── desktop only ──────────────────────────────────────────────────────    │
│   AI ACCESS (MCP)   ● running    http://127.0.0.1:47821/mcp   [COPY]          │
│   Claude Code [COPY]  Claude Desktop [INSTALL]  Cursor [INSTALL]              │
│   Codex [COPY]  OpenCode [COPY]  VS Code [INSTALL]                            │
└────────────────────────────────────────────────────────────────────────────┘
```

Three equal tiles; a tile whose transport is unavailable is disabled with the reason in its "i" bubble. On desktop,
clicking USB or Bluetooth expands the tile into a device list in place. The last device is reconnected automatically
when possible. The MCP block is the only difference between the shells.

**Dashboard**

```
┌───────────────────┬──────────────────────────────────────┬─────────────────────────────────┐
│ LIVE              │                                      │ MODULES                          │
│ BATTERY           │                                      │ ┌─────────────┐ ┌─────────────┐  │
│  24.1 V   78 %    │                                      │ │ TEMPERATURE │ │ ENCODER     │  │
│ MOTOR             │        board image (largest          │ │   31.4 °C   │ │    ◔  42    │  │
│  18 400 rpm  60 % │        element, centred),            │ └─────────────┘ └─────────────┘  │
│  3.2 A    77 W    │        hotspots on connectors,       │ ┌─────────────┐ ┌─────────────┐  │
│ TEMPERATURE       │        state rings, LED glow         │ │ DISTANCE    │ │ MOTION      │  │
│  31 °C            │                                      │ │ ▮▮▮▮▯▯  87mm│ │  [3D cube]  │  │
│ STATE             │                                      │ └─────────────┘ └─────────────┘  │
│  RUNNING          │                                      │                                  │
├───────────────────┴──────────────────────────────────────┴─────────────────────────────────┤
│ CONTROLS   [ TRIG ]  [  +  ]  [  −  ]      LED ▮▮▮▮▮▮▯▯▯▯      BRUSH ○      OUTPUTS ARMED ◯   │
└──────────────────────────────────────────────────────────────────────────────────────────────┘
```

- Left column: the fixed vitals (battery, motor, temperature, state). Always the same, so the eye learns it.
- Centre: the board. Hovering a connector raises a `ConnectorCard`: Simple = name, what it is for, what is plugged in
  according to the active configuration, pin list; Expert adds nets, GPIO, levels, limits and live pin states.
  Connectors used by the active configuration have an ink ring; active ones (motor on, button down) an accent ring;
  faults a red ring. Clicking a connector selects its node (and offers "Show in Configuration").
- Right column: one card per module of the **active configuration**, generated from widget hints (§7.7). Cards are
  uniform in size (1 × 1 or 2 × 1), ordered as on the canvas, top to bottom.
- Bottom bar: the hardware as controls. The three buttons are drawn as the physical buttons and can be pressed
  (pointer down = held, with a visible "virtual" tag); they light when the real button is pressed. The LED strip is
  mirrored pixel-exact. Buttons absent from the configuration are shown disabled, not hidden. `OUTPUTS ARMED`
  appears only during preview (§3.8d).

**Configuration**

```
┌───────────────┬────────────────────────────────────────────────────────────┬──────────────────┐
│ ADD  [search] │  [+]  [undo] [redo] [tidy]                    100 %  [fit]  │ MOTOR            │
│ ON THE BUS    │                                                            │ motor · Motor    │
│  SHT40  0x44 +│   ┌ BUTTON ──────┐        ┌ MOTOR ───────────┐             │                  │
│ INPUTS        │   │ trig         │        │◆ enable     rpm ●│ 18 400      │ PROTOCOL  [PWM▾] │
│  Button       │   │      down ◆──┼────────┼◆               ●│             │ FREQUENCY 1000 Hz│
│  Battery      │   │   pressed ◆  │        │● speed   level ●│ 60 %        │ MAX SPEED ⓘ 100 %│
│  Temp. probe  │   └──────────────┘   ┌────┼●                 │             │   ⚑ in Settings  │
│ OUTPUTS       │   ┌ LEVELS ──────┐   │    └──────────────────┘             │ START RAMP 0.5 s │
│  Motor …      │   │◆ up   value ●┼───┘                                     │ …                │
│ QWIIC DEVICES │   │◆ down        │ 60                                      │ ── Expert ──     │
│ LOGIC  MATH   │   └──────────────┘                                         │ TACHO PPR  2     │
│ TIME  COLOR … │                                                            │                  │
├───────────────┴────────────────────────────────────────────────────────────┴──────────────────┤
│ PROBLEMS  none                                                                                  │
└────────────────────────────────────────────────────────────────────────────────────────────────┘
```

**Settings**

```
┌──────────────────┬───────────────────────────────────────────────────────────────────────┐
│ [⌕ Search      ] │ SETTINGS OF DEFAULT                          Stored on the device at once │
│                  │ Configuration [Default ▾]                                                 │
│ ▌Use             │ SPEED       Speed levels ⓘ   [40] [70] [100] [+]   [Reset]                │
│  My vacuum       │                              Changed for “Default” · its default is 30/60/100 │
│  Safety          │ MOTOR       Maximum speed ⓘ  ━━━━━━━━━━━━━■  100 %                       │
│  Device          │                              For “Default”                               │
│  App             │ LED STRIP   LED brightness   ━━━━■━━━━━━━━━   30 %                       │
│                  │ [Reset all to defaults]   Edit which settings appear                      │
└──────────────────┴───────────────────────────────────────────────────────────────────────┘
```

Sections left, one column of groups right (on a phone the sections become chips above it). The search filters every
section's rows at once. *Use* stores set values at once (no Apply); *My vacuum*, *Safety* and *Device* store on the
device at once, for every configuration; *App* stores in the app. "Edit which settings appear" opens the pin list.

**Device panel** (drawer from the link chip): tabs *Configurations* (list with note, size, active marker; switch,
rename, duplicate, delete, import, export JSON), *Drivers* (bundled / installed, version, in use; load file,
validate, test, install, remove, export), *Bus* (Expert: scan, raw transfer, trace), *Firmware* (version, update),
*Log*, and *Simulator* when connected to one.

### 9.6 Node editor interaction

Blender is the reference; deviations favour discoverability.

| Action | How |
|---|---|
| Add | Drag from the palette onto the canvas · click `+` (or press `A` / `Shift+A`, or double-click empty canvas) for a searchable menu at the pointer · drag a wire into empty space and release: the menu opens filtered to node types with a compatible port and connects on choice |
| "On the bus" | The palette's top section lists devices found by the last scan with a matching driver (`SHT40 0x44 +`). One click adds the node with address filled in. This is the fastest path from plugging in a sensor to using it |
| Connect | Drag from port to port, or from a port onto a module's body (its first free input that fits, or its first output that fits). Snap radius 24 px, 40 px with a finger. While dragging, fitting ports stay, the others dim, the one under the pointer grows, and a line next to the pointer says what a drop does: "replaces Speed › Value" (that wire turns dashed), "connects to Mix › A", or why a port refuses the wire ("Text does not go into number: a text output only goes into text inputs.") |
| Fan-out and collecting inputs | An output takes any number of wires and shows their count from 2 on; it is filled when wired, and a bool output glows while true. An input takes one wire, except a collecting input: a pill with a slot per wire and one free slot, up to 8 |
| Loops | A wire that would close a loop without a unit delay is refused while dragging ("Would make a loop – release to insert a Previous value"); letting go inserts a Previous value into it in one step. Where a Previous value cannot carry the type (color, text) the drop is refused. A module into itself is a loop too |
| Range mismatch | A small `↔` badge on the wire; clicking it inserts a pre-filled Map Range |
| Move, remove, insert | A drag from a wired input picks its wire up: dropped on another input it moves, on empty canvas it goes. Either end of a wire can be grabbed with the mouse. A selected wire (click or tap, 16 px hit area) carries a bar with *Insert module* (the add menu, filtered to modules that fit into it) and *Remove*; `Delete` removes it too. A module dragged onto a wire it fits into goes into it; the wire lights up first. `Escape` cancels a wire being dragged |
| Context menus | Right-click, long-press (touch), the menu key or `Shift+F10`. Wire: Insert module, Remove. Port: Disconnect, Connect to…. Module: Duplicate, Rename, Disconnect all, Delete. Canvas: Add module, Paste, Tidy up |
| Highlighting | Hovering a port lights its wires; a selected module lights all of its wires |
| Wiring without a mouse | The inspector lists each input's *Source* (a list of the outputs that fit), each collecting input's sources with *Add a source…*, and each output's wires with *Goes to…*; every wire there has a remove button |
| Touch | A port drags at once; a long-press opens the context menu; a tap selects a wire and shows its bar; two fingers pan and zoom |
| Hidden ports | A parameter change that would hide wired ports (`show_if`) asks first and names the wires; confirmed, the change and the removed wires are one undo step |
| Delete | Select + `Delete` / `Backspace`; links go with the node; undo restores both |
| Inspect | Selecting a node fills the inspector (right). Frequent parameters also appear inline on the node as compact fields, as do unconnected inputs with defaults (Blender-style socket fields) |
| Live values | Every output port shows its current value next to it (mono, fixed width). Bool ports fill when true; pulse ports flash for 150 ms; invalid shows `--` in the warn colour. Wires of a true bool are solid, false are hollow. Hovering a wire shows value, type, unit and a 10 s sparkline |
| Node state | Header stripe: neutral = ok, warn = init / stale / overrun, red = error / missing with the reason in the tooltip and in the problems bar |
| Parameters | `Field` rows in the inspector grouped *Main* / *Expert*; `show_if` hides irrelevant ones; a flag toggle on each row pins it to the Settings tab |
| Selection, navigation | Click, shift-click, box select; `F` frames selection, `Home` frames all; scroll zooms, space/middle drag pans; minimap bottom-right in Expert mode |
| Organise | `Tidy` auto-layout (left-to-right by topological depth); snap to grid; double-click a node title to rename (label; the id follows as a slug in Simple mode and is editable in Expert) |
| Copy / paste, duplicate | `Ctrl/Cmd+C/V/D`; pasted nodes get fresh ids; resource conflicts are flagged, not prevented |
| Undo / redo | `Ctrl/Cmd+Z`, `Shift+Ctrl/Cmd+Z`; unlimited within the session; covers LLM edits |
| Preview and Apply | Every valid edit runs on the device within about 200 ms; the header shows `PREVIEW`. Apply stores it. With errors the device keeps the last valid graph and the problems bar says exactly what blocks the preview |
| Output safety | During preview, motor and brush nodes carry a `DISARMED` tag and show the level they would output; the `Outputs armed` switch on the Dashboard bar enables them. With only motor and brush it arms at once; with actuators or modules that send commands it asks first every time and names them, and a preview that adds one drops the arm |

Node anatomy: title bar (category glyph, label, state stripe), inputs left / outputs right aligned in rows, inline
fields below, fixed width 208 px (wide variant 272 px for displays). Category is shown by the glyph and a thin
top line in ink — not by filling nodes with colour; colour belongs to ports and wires.

### 9.7 Empty, error and disconnected states

| Situation | What the user sees |
|---|---|
| No device | Connect screen. Tabs are reachable only with a device or simulator; an imported file can be opened in the simulator |
| Connecting | The chosen tile shows progress steps (port, handshake, catalog, graph); cancel available |
| Unsupported browser | USB/Bluetooth tiles disabled with reason; simulator and a download link for the desktop app |
| Firmware too old / too new | Blocking card: versions, `UPDATE FIRMWARE` or "update the app" |
| Link lost | Header link chip turns warn `RECONNECTING…`; content stays visible and dims slightly, controls disabled; after 10 s: `DISCONNECTED · RECONNECT`. A note says an unsaved preview was reverted on the device; the working graph is kept in the app and can be re-sent |
| Safe mode | Red `SAFE MODE` badge with the reason; Configuration tab opens the offending configuration read-only with its problems, actions: fix and apply, switch configuration, load default |
| Fault | Header shows the fault name in red next to STOP; Dashboard state reads e.g. `OVERCURRENT`; one line says what clears it |
| Stop latched | `STOPPED · RESET` in the header; motor and brush cards show `STOPPED` |
| Sensor missing | Node stripe red, card shows `--` and `NOT CONNECTED`; other modules unaffected |
| Empty graph | Canvas: "Add a module" + `+` |
| No modules on Dashboard | "This configuration has no modules." + `OPEN CONFIGURATION` |
| Invalid import | Dialog listing problems; nothing is changed |

### 9.8 Simple and Expert

| | Simple | Expert adds |
|---|---|---|
| Board | Connector name, purpose, connected module, pin function | Nets, GPIO numbers, levels, limits, live pin states, rails, test points, I2C addresses |
| Editor | Labels, main parameters, live values; outputs meant for everyone | Node ids, expert parameters and outputs (raw sensor axes, bit masks), `expression` and `previous` nodes, tick time, minimap, wire activity |
| Palette "On the bus" | Found modules, numbered ("2nd") or by hub channel | I2C addresses |
| Dashboard | Module cards | Raw values, addresses, poll rate, bus errors per module |
| Device panel | Configurations, Drivers (maker, version, origin; install from the library), Firmware | Driver files (load, test, export) and ids, Bus tools, Log, protocol statistics, simulator addresses |
| Activity | Command title, plain text with module and parameter names | MCP tool name, text with ids |
| Motor | PWM and servo, maximum speed, ramps | Signal timing (PWM frequency, pulse rate and widths), duty range, inversion, tacho, experimental protocols |

The switch is global, in the footer, remembered per installation. Default: Simple.

An output marked `expert` (a raw value an ordinary user has no use for) stays hidden in Simple mode until a link uses it,
so a configuration built in Expert mode never hides what it depends on. When a new module is wired automatically (a
wire dropped on empty canvas), it is wired through a port meant for everyone where one fits.

### 9.9 Where "i" bubbles go

Next to: every parameter whose descriptor has `info`; the tiles on the Connect screen (requirements); Apply and the
`PREVIEW` badge (what preview means, when it reverts); `OUTPUTS ARMED`; each Protection and Power setting; the
`logic_level` parameter (jumper JP60); LED brightness (5 V current limit); port tooltips (type, unit, range). Never
next to something self-explanatory. Text is at most two sentences and comes from descriptors or one strings file
(`ui/strings.ts`), so wording is reviewed in one place.

---

## 10. Testing strategy

No test needs hardware. The layers build on each other; a milestone is done when its layer is green.

### 10.1 Host unit tests (C, Unity, plain CMake)

Plain host CMake rather than the ESP-IDF linux target: the core has no IDF dependency, the build is seconds, and the
same build system produces the WASM module. Run with `npm run test:core` (CMake + CTest), with ASan and UBSan in CI.

| Suite | Covers |
|---|---|
| `test_expr` | Parser, precedence, every function, error positions, `nan` rules |
| `test_value`, `test_config`, `test_validate` | Conversions; parsing; every validation rule with a positive and a negative corpus file |
| `test_runtime` | Topological order, cycles with `previous`, invalid propagation, hot swap with state carry-over, overrides, parameter updates, limits |
| `test_nodes_*` | Every node type: table-driven input sequences over virtual time → expected outputs |
| `test_drv_load`, `test_drv_exec` | Every op, byte templates, static time budget, bounds, error paths, tracing |
| `test_drivers_bundled` | Loads every file in `drivers/` and runs its test vectors |
| `test_motor`, `test_safety` | Start/stop sequences against the plant: MOT_EN only drops at tacho = 0 or timeout, no pulsing, hard cut on fault, under-voltage, over-temperature, stop latch, preview inhibit, link-loss revert, watchdog |
| `test_buttons`, `test_leds` | Debounce, click/long, virtual presses expiring; ranges, current limiting |
| `test_proto`, `test_xfer`, `test_storage` | Every command through the byte interface, error codes, chunked transfer with CRC, atomic writes, boot fallbacks, safe mode |
| `test_examples` | The three configurations load, validate and behave (scripted button presses → motor level) |

### 10.2 Simulator integration tests (TypeScript against the WASM core)

Vitest loads `@caznic/sim` in-process: the real `client.ts` / `session.ts` talk to the real firmware core. Covers the
handshake, catalog, preview/apply/revert, configuration management, driver install and test, telemetry maps across
hot swaps, reconnect behaviour (transport dropped mid-transfer), and the validation parity corpus (app validator and
device validator must agree on every file).

### 10.3 Frontend tests

- Unit (Vitest): graph edit operations, validation, settings derivation, layout, framing, App API input schemas.
- Component (React Testing Library): fields, node view states, widgets with fixed live values.
- End-to-end (Playwright, Chromium, web shell + simulator): connect to simulator; build the default graph from an
  empty canvas; drag a slider module to the LED strip and see the strip mirror follow; press the virtual trigger and
  see rpm rise; Apply, reload, state persists; import/export; settings edit; fault injection shows the fault state.
  Screenshot comparisons for the four main screens in both themes guard the design. The node editor's wiring rules
  (§9.6) each have a test that runs twice, with the mouse and in a second project with touch emulation (real touch
  events for drags and long-presses); each sets up its modules by pasting a configuration fragment.
- Accessibility: axe checks in Playwright; keyboard path through connect → add node → connect ports.

### 10.4 Desktop and MCP tests

- `cargo test`: line batching, transport state machine against `caznic-tool run --tcp`, MCP bridge with a fake
  webview responder, config-file editing for client install (fixtures, backup behaviour).
- MCP end-to-end: a script with the official TypeScript MCP client connects to the running desktop app (simulator
  transport), lists tools, and executes a scenario: add nodes, connect, validate, press a button, read values,
  validate + test + install a driver. Run locally and in `desktop.yml` on macOS.

### 10.5 Hardware smoke test (owner, after M15; `docs/HARDWARE-SMOKE-TEST.md`)

Bench supply 12–24 V with a 200 mA limit first, JP60 cap on 1–2 (3.3 V); raise the limit only for steps 9–11.

1. Flash from the desktop app and from the browser; device appears as `Caznic-XXXX` on USB and BLE.
2. Connect over USB, then BLE: same screens, values update, ping stable for 5 minutes.
3. Dashboard shows battery voltage within 1 % of the supply; NTC plausible; STAT LED on.
4. Buttons TRIG / PLUS / MINUS light up in the UI; virtual presses act like real ones.
5. LED strip (10 pixels): level follows PLUS/MINUS in the default configuration; brightness limit holds.
6. Qwiic: plug SHT40, encoder, VL6180X, OLED one by one: scan finds them, "On the bus" adds them, values live; unplug
   → `NOT CONNECTED`, replug → recovers.
7. Motor signal without load (USB only): J61 pin 2 shows 1 kHz PWM following the level (scope).
8. MOT_EN: D23 on while running; after release, MOT_EN drops only after the coast-down timeout (no tacho connected: 3 s).
9. ESC + turbine on battery: start, three levels, stop; rpm shown; MOT_EN drops when the tacho reaches zero.
10. Over-current: set the limit to 2 A, run → cut within the alert, fault shown, reset works.
11. Brush on/off with load; D28 follows.
12. Apply a changed configuration, unplug USB, power-cycle: behaviour persists. Switch between the three example
    configurations with one click.
13. Hold PLUS + MINUS during power-up: safe mode.
14. Leave idle for the sleep time: device sleeps; a button wakes it and the press counts.
15. Xiaomi UART (experimental): only if the PWM path is confirmed and a Xiaomi ESC is at hand.

---

## 11. Milestones

Branch `caznic-os`. **One commit per milestone**, each self-contained: it builds, its tests pass, and it leaves the
tree usable. Commit subject: `CaznicOS M<n>: <title>`. Every milestone lists what can be verified without hardware —
which is everything, by design.

| M | Title | Content | Verified without hardware by |
|---|---|---|---|
| 0 | Scaffold | Folder tree, root workspace, licences, `.clang-format`, `.editorconfig`, README, CONTRIBUTING, ARCHITECTURE stub, CI skeletons, host CMake with Unity and one passing test | `npm run test:core` runs; CI green |
| 1 | Core base | `value`, `err`, `json`, `hexbytes`, `expr`, `mem`, `limits.h`, `hal.h`; host HAL with virtual clock | `test_expr`, `test_value` |
| 2 | Graph runtime | `node.h`, catalog, config parser, validation, compile, runtime (tick, hot swap, overrides); all Logic / Math / Time / Color & Text / Constant nodes; `caznic-tool check-config`, `catalog`; schema `config-1` | `test_config`, `test_validate`, `test_runtime`, `test_nodes_*`; catalog JSON generated |
| 3 | Driver interpreter | `drv_load`, `drv_exec`, `drv_node`, `drv_display`, `drv_registry`, `i2cbus` on the fake bus, `gfx`; schema `driver-1`; the 13 driver files with test vectors; `caznic-tool check-driver`; `DRIVERS.md` | `test_drv_*`, `test_drivers_bundled`; `npm run check:drivers` |
| 4 | Services and on-board nodes | `rails`, `safety`, `motor` + `motor_pwm` + `motor_servo`, `brush`, `battery`, `ntc`, `buttons`, `leds`, `statled`; nodes `button`, `battery`, `ntc`, `chip_temp`, `device`, `motor`, `brush`, `led_strip`, `status_led`; plant model; the three example configurations | `test_motor`, `test_safety`, `test_buttons`, `test_leds`, `test_examples` |
| 5 | Protocol and storage | `frame`, `proto`, all commands, telemetry, `storage` on the host file system, boot logic incl. safe mode and fallbacks; `caznic-tool run`; `PROTOCOL.md` | `test_proto`, `test_xfer`, `test_storage`; a scripted session over stdio |
| 6 | WASM simulator | Emscripten build, `sim_cmds`, `@caznic/sim` package (worker + in-process), IndexedDB persistence | Vitest: hello, load graph, press button, read telemetry through the WASM module |
| 7 | ESP32 port | `port_esp32/*`, `main.c`, `tasks.c`, partition table, sdkconfig, `build.sh`, embedded drivers and default configuration | `idf.py build` succeeds without warnings; size report; binaries + manifest produced (not run) |
| 8 | App foundation | `@caznic/app`: protocol types, framing, client, session, transfer, store, live buffers, App API registry and first commands, design tokens and components, frame, Connect screen with simulator; web shell dev server | Vitest; Playwright: connect to simulator, header shows device state |
| 9 | Configuration tab | Editor (nodes, ports, wires, palette, inspector, problems bar), edit operations, undo/redo, local validation, live preview, live values on ports, Apply / Revert, arm switch | Playwright: build the default graph from empty; values live; Apply persists across reload; parity corpus |
| 10 | Dashboard and Settings | Board view with assets and connector cards, live column, widget registry and widgets, hardware controls (virtual buttons, strip mirror), Simple/Expert; derived Settings tab; device settings | Playwright: example configurations render their widgets; virtual trigger runs the simulated motor; settings edits preview |
| 11 | Device panel | Configuration management, import/export, driver manager (load, validate via WASM, test, install, remove, export), bus tools, log, simulator panel, "On the bus" palette section | Playwright: install a new driver file into the simulator and use it in a graph |
| 12 | Web shell | Web Serial and Web Bluetooth transports, esptool-js flash flow, PWA/offline, unsupported-browser states, static build | Transports unit-tested against mocked browser APIs; flash flow against a mocked ESP loader; offline build served and loaded |
| 13 | Desktop shell | Tauri app, native serial and BLE transports, native flasher, device lists, packaging config | `cargo test` incl. TCP loopback to `caznic-tool`; app runs with the simulator on macOS; `tauri build` in CI for both platforms |
| 14 | MCP | `rmcp` server, bridge, generated tool list, activity feed and Follow AI, stdio proxy, client install panel; `MCP.md` | MCP end-to-end scenario against the simulator; manual check with Claude Code |
| 15 | Completion | `motor_xiaomi` (experimental), native `is31fl3741`, display and LED mirrors polished, screenshot baselines, `NODES.md` generated, `HARDWARE-SMOKE-TEST.md`, release workflow | All suites green; Xiaomi frames checked against captured byte sequences in a unit test |

Order rationale: the firmware core comes first because everything else is checked against it; the simulator (M6)
exists before any UI so the app is never developed against a mock; the ESP32 port (M7) is done while the core is
fresh, and CI keeps it compiling from then on.

**After M15.** Later milestones follow `PROPOSAL-code-drivers-buses-screens.md` §6; its status line says which are
done. M17–M22 are done. **M23, custom blocks: runtime, is done**: the spike (clang in the WebView, WAMR under
Emscripten), WAMR 2.4.6 with metering, the `drvvm` task and the iosched hand-off, package transfer with hash, the
native back end, `caznic-tool driver`, and from M24's list already `drivers_build` and the guide's code section
(§5.10, DRIVERS.md "Code"). Verified without hardware by `test_vm` (module rules, budgets, traps), `test_code_*`
(loader, nodes, vectors, back-end parity, end to end), `test_kvstore` and `test_proto_code`, SDK reproducibility
(`caznic-driver build --check`) and the app's Vitest cases; on hardware by HARDWARE-SMOKE-TEST.md §17. **M24, custom
blocks: AI and examples, is done**: `pid` as the SDK example of a logic block, and `bno085` (SH-2 over SHTP) and
`icm20948_fusion` (Madgwick) as bundled native drivers, each with test vectors that both back ends pass; the catalog
lists bundled code packages. On hardware by HARDWARE-SMOKE-TEST.md §18. **M25, the review pass, is done**: as M16, in
both designs, in Simple and Expert. Eight reviews (firmware core, set values and swaps, J40 and actuators, drivers,
the app's logic, the editor, dashboard and settings, docs and the desktop shell) found about 100 defects; the fixes
each come with a regression test (`test_swap_values`, `test_actuator_hold`, `test_menu_chord`, `test_drivers_review`,
the app's `review-fixes` tests and the e2e specs `review` and `editor-review`). Among them: a swap that adds a module
that moves drops the arm, as do STOP and a latched fault, and an app that is gone; STOP holds an actuator in the
middle of its sequence; releasing SPI leaves an RS-485 DE line alone; the device menu opens only on a display that
works; dialogs no longer block STOP. The driver interpreter level is 2, and an actuator file requires it (§5.7).

---

## 12. Risks and open questions

### 12.1 Risks

| # | Risk | Mitigation |
|---|---|---|
| R1 | **Nothing runs on hardware before the end.** Bugs in `port_esp32` (timing, ISR, BLE throughput, RMT, LittleFS) only show in the smoke test. | Port layer is thin and logic-free; it reuses API calls proven on this board by the test suite; smoke checklist targets exactly this layer; safe mode and USB flashing make recovery easy. Expect a short fix round after first contact. |
| R2 | Simulator fidelity: the plant model is a guess; real ESCs, tacho signals and sensors behave differently. | Sequencing logic is tested against rules, not against realism; all timing constants are parameters; fake devices replay real byte sequences recorded in test vectors. |
| R3 | Xiaomi UART ESC did not work in the test suite; the cause is unknown (frames, wake-up, levels, RX inversion, or V_MOT). | Behind the protocol interface, experimental, last milestone, not part of the default. Needs a logic-analyser session by the owner; plan a capture of an original Xiaomi controller. |
| R4 | Browser flashing over USB-Serial-JTAG may need a manual BOOT/RESET and a second port selection. | Manual path is designed into the flow; desktop flashing (`espflash`) is the dependable route. |
| R5 | BLE throughput and reconnects differ between Web Bluetooth, CoreBluetooth and WinRT. | Telemetry is droppable and rate-capped; transfers are chunked with CRC and retry; 10 s reconnect window. |
| R6 | Emscripten is not installed and adds a toolchain. | One brew/emsdk install; CI action; fallback = native simulator over TCP with a WebSocket bridge (transport-only change). |
| R7 | `rmcp` API details (manual `ServerHandler`, tool-list-changed) and client deep-link formats change quickly. | Verified items are marked; snippets live in one table with dates; the bridge keeps the SDK surface small; fallback to generated static tool table. |
| R8 | JSON on the device: memory and parse time for 32 kB graphs and the catalog. | PSRAM for all JSON; graph compile off the control task; limits enforced; catalog cached by hash on the app side. |
| R9 | A preview graph could start the turbine unexpectedly while someone holds the device. | Outputs disarmed during preview by default, explicit arming, STOP always visible, virtual presses and overrides expire, link-loss revert. |
| R10 | Open BLE without pairing lets anyone nearby connect and run the motor. | See Q4; a Bluetooth mode setting exists from the start (`always` / `after button press` / `off`). |
| R11 | Rail budget: several Qwiic devices can exceed 3V3_EXT (0.25–0.31 A); the LED strip can exceed 5V_EXT. | Per-driver `current_ma` and a validation warning; LED current estimator; load-switch faults are detected and named. |
| R12 | Scope: one engineer, firmware + simulator + app + desktop + MCP. | Milestones are independently valuable; M0–M11 already give a complete product on the web with the simulator; M13–M15 can slip without blocking. |
| R13 | PSRAM ECC option and LittleFS component compatibility with ESP-IDF 6.0.1 are unconfirmed. | Checked at M7; fallbacks named in §3.5 and §3.6. |

### 12.2 Open questions for the product owner

| # | Question | Assumed until answered |
|---|---|---|
| Q1 | Licence for CaznicOS (the repository has no LICENSE file yet)? | MIT for code and drivers |
| Q2 | Is the on-board **BOOT button** meant to be usable in configurations, and should brush PWM be offered despite the slow switch? | No to both |
| Q3 | Motor logic level: the firmware cannot read jumper JP60. Is a `logic_level` parameter on the motor node acceptable, or will a future board revision make it readable? | Parameter, default 3.3 V |
| Q4 | Bluetooth security: open connection, connection only after a button press, or passkey pairing (no display to show one)? | Mode setting, default `always`, to be tightened before a public release |
| Q5 | Where is caznic.xyz hosted, and who deploys (GitHub Pages from this repository, or elsewhere)? | Build artifact only; deploy job prepared, disabled |
| Q6 | Code signing: is there an Apple Developer ID and a Windows certificate? | Unsigned development builds |
| Q7 | MCP access control: is "localhost only + Origin check" enough, or should a token be required? May an LLM arm the outputs and flash firmware without a click in the app? | No token; arming allowed and shown; flashing needs one confirmation click in the app |
| Q8 | Default protection values: 20 A, 3.0 V per cell, 80 °C NTC, sleep after 10 min — right for the target vacuums? Typical tacho pulses per revolution? | As stated; `tacho_ppr` 2 |
| Q9 | Default configuration details: LED count 10 (strip A), levels 30 / 60 / 100 %, brush follows the trigger — as intended? | Yes |
| Q10 | Should a display get richer content than four text lines and a bar (icons, big numerals, pages)? | Lines + bar in version 1; since M18 twelve screen types, up to four screens per display |
| Q11 | C code style: keep the house style of the existing V2 firmware (`moduleVerb()`, `t_` parameters, `m_` statics) as planned in §3.11? | Yes |
| Q12 | Is English-only UI final, or should strings be prepared for translation? | English only; all UI strings in one file so translation stays possible |
| Q13 | Are GPIO nodes for the unpopulated expansion header J40 (IO2, IO10–IO13) wanted in version 1? | No; the resource model already allows adding them |
