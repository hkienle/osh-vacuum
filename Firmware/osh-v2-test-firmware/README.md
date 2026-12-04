# osh-v2-test-firmware

Test tool for the [Main PCB V2](../../Hardware/v2/Main%20PCB/README.md) and everything attached to it (HMI boards,
motor/ESC, brush, NTC, Qwiic breakouts). Every function of the board can be switched and read on its own, every
component has a PASS/FAIL test, and a "vacuum" flow drives the motor from the buttons like the finished device.

How the board works: [ELEKTRONIK_V2_ERKLAERUNG.md](../../Hardware/v2/ELEKTRONIK_V2_ERKLAERUNG.md).
Scope and design: [PLAN.md](PLAN.md). Wire protocol: [PROTOCOL.md](PROTOCOL.md).

```
Board ──USB or BLE──> osh-v2-test backend (Mac) ──┬── web UI (browser)
                                                  ├── CLI
                                                  └── MCP (Claude)
```

| Folder | Content |
|---|---|
| `firmware/` | ESP-IDF v6 project (C): JSON protocol over USB-Serial-JTAG and BLE (Nordic UART), drivers for the board and all Qwiic breakouts |
| `backend/` | `osh-v2-test`: Python backend that owns the link to the board, serves the UI, runs the component tests, CLI and MCP server |
| `web/` | Web UI (Vite + React), built into `web/dist` and served by the backend |
| `osh-v2-test` | Starter script: creates the Python venv and builds the UI on first use |

## Firmware

ESP-IDF v6.0.1 installed with EIM (`~/.espressif`, same setup as AAT_001_01).

```bash
cd firmware
./build.sh                 # build
./build.sh flash           # build + flash, port auto-detected (/dev/cu.usbmodem*)
```

Flashing goes over the board's USB-C. If the port does not show up: hold BOOT, press RESET, release BOOT.
USB carries only the protocol; ESP-IDF log output goes to UART0 (J40 pins 11/12).

After boot everything is off except 3V3_EXT (needed for the INA237, the NTC and the overcurrent alert).

## Backend and UI

```bash
./osh-v2-test              # backend + UI on http://localhost:8765, opens the browser
./osh-v2-test serve --sim  # same with a simulated board (no hardware)
```

The start screen offers USB or Bluetooth. Requirements: Python ≥ 3.10, Node ≥ 18 (only to build the UI).
On macOS the terminal needs Bluetooth permission for BLE.

## CLI

All commands go through the running backend (started automatically if needed):

```bash
./osh-v2-test connect usb
./osh-v2-test cmd sw name=mot on=true
./osh-v2-test cmd i2c.scan
./osh-v2-test cmd dev.set 'devices=[{"id":"imu","type":"icm20948","addr":105}]'
./osh-v2-test tests                  # list of component tests
./osh-v2-test test akku              # one test, questions are asked in the terminal
./osh-v2-test check                  # full board check, report in backend/logs/reports/
./osh-v2-test log -n 50              # shared log of UI, CLI and MCP
./osh-v2-test estop
```

## Claude (MCP)

The repository's `.mcp.json` registers `osh-v2-test` as an MCP server, so a Claude Code session in this repository can
operate the board (`board_command`, `board_state`, `board_test`, `board_answer`, `board_estop`, `board_log`). It uses
the same backend as the UI; whatever the UI shows, Claude sees, and the other way round.

## Safety

- Overcurrent: INA237 alert → PWR_FLT_N interrupt switches MOT and BRUSH off within microseconds (`safety` ocp).
- Link loss: if the client that switched MOT/BRUSH/motor signal on stops sending for 3 s, they go off (`safety` link).
- Both can be switched off on purpose; the UI shows it.
- Rules (e.g. MOT off only once the tacho reads 0) produce warnings, the direct switches still act.
- MOT_EN switches the battery to J20 and V_MOT together. To test the motor signal without motor power, run on USB only.
