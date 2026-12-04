# CaznicOS

Firmware and configuration app for the open-source vacuum controller
([Main PCB V2](../../Hardware/v2/Main%20PCB/README.md), ESP32-S3).

The board runs standalone. What it does is a node graph stored on the device: inputs (buttons, sensors, battery),
logic (map, compare, toggle, …) and outputs (motor, LED strip, display). The app edits that graph live over USB or
Bluetooth, stores several named configurations on the device and shows everything the board measures.

| Part | Folder | Status |
|---|---|---|
| Firmware (ESP-IDF 6, C) | `firmware/` | in progress |
| Simulator (firmware core on the host and as WebAssembly) | `sim/` | in progress |
| App (React, shared by web and desktop) | `app/` | in progress |
| Web app for caznic.xyz (Web Serial, Web Bluetooth) | `shells/web/` | in progress |
| Desktop app (Tauri, macOS and Windows, with MCP server) | `shells/desktop/` | in progress |
| Drivers for Qwiic / STEMMA QT devices (one JSON file each) | `drivers/` | in progress |

Design and scope: [docs/PLAN.md](docs/PLAN.md). AI access through the desktop app: [docs/MCP.md](docs/MCP.md).

## Develop

Node 22 or later for the apps; Rust (stable) for the desktop app; ESP-IDF 6.0.1 for the firmware.

```bash
npm install
npm run dev               # web app on http://localhost:5180
npm run dev:desktop       # desktop app (Tauri) with the MCP server on 127.0.0.1:47821
npm test                  # core, drivers and app tests
npm run test:native -w @caznic/desktop   # Rust tests of the desktop app
npm run build:desktop     # macOS .app/.dmg or Windows installer
npm run firmware:build    # ESP-IDF build; firmware/build.sh flash writes it to a board on USB
```

Both apps flash the firmware they ship with: build it, then `npm run firmware:copy` puts the images and their
manifest into both shells.

## Licence

MIT, see [LICENSE](LICENSE). Third-party code keeps its own licence (`firmware/components/core/third_party/cjson`,
`sim/third_party/unity`, both MIT).

Code blocks (M23) bring more third-party code:

- **WAMR** 2.4.6, the WebAssembly runtime of code blocks, in the firmware, the simulator and `caznic-tool`:
  Apache-2.0 WITH LLVM-exception, vendored in `firmware/components/wamr` (its `LICENSE` kept as published).
- **musl** float math, compiled into every code module: MIT, in `sdk/runtime/musl` (its `COPYRIGHT` kept).
- **compiler-rt builtins** (`libclang_rt.builtins`), linked into every code module: Apache-2.0 WITH LLVM-exception.
  The LLVM exception lets the modules carry these parts without the licence's notice conditions.
- **clang, lld and LLVM 21** as WebAssembly (`@yowasp/clang`), the compiler of `@caznic/sdk`, shipped with the
  desktop app: Apache-2.0 WITH LLVM-exception for the LLVM parts (the npm package itself states ISC).

The desktop app carries their full licence texts in
`shells/desktop/src-tauri/resources/THIRD-PARTY-NOTICES.txt`.
