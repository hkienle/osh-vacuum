# Open Source Vacuum Cleaner

![OSH Vacuum: an open controller for vacuum cleaners](docs/images/hero.png)

OSH Vacuum is open-source hardware and software for building your own vacuum cleaner: a controller board for high-RPM
impellers, a breakaway HMI panel with LED strips and buttons, and **CaznicOS**, the firmware and app that decide
what the vacuum does. Wire up a motor, buttons, LEDs and Qwiic modules, then configure their behaviour live, without
writing code.

> **Note:** The project is in active development. The V2 boards are ordered and in bring-up; documentation is added
> as it goes.

---

## Hardware

![Main PCB V2 with its connectors](docs/images/hardware-overview.png)

### V2: main board and HMI panel

<table>
  <tr>
    <td width="50%"><img src="docs/images/main-pcb-iso.png" alt="Main PCB V2, 3D view"></td>
    <td width="25%"><img src="docs/images/main-pcb-top.png" alt="Main PCB V2, top"></td>
    <td width="25%"><img src="docs/images/main-pcb-bottom.png" alt="Main PCB V2, bottom"></td>
  </tr>
  <tr>
    <td align="center">Main PCB, 3D view</td>
    <td align="center">Top</td>
    <td align="center">Bottom</td>
  </tr>
</table>

**Main PCB** (68 × 90 mm, 4 layers, made for JLCPCB assembly)
- XT60 battery input with 25 A fuse, TVS and current/voltage measurement (INA237)
- ESP32-S3 with USB-C and Bluetooth
- Switched XT60 motor output for an ESC, motor signal connector with PWM and tacho, selectable 3.3 V / 5 V level
- Second switched output for a brush, with freewheel diodes
- 4 × Qwiic for sensors, displays and encoders, NTC input, expansion header

<img src="docs/images/hmi-pcb-top.png" alt="HMI PCB V2" width="260" align="right">

**HMI PCB** (2 layers): a breakaway panel with WS2812B LED strips and button boards, connected to the main board with
JST PH cables.

First batch ordered in November 2026, currently in bring-up.

📖 **[Hardware V2 documentation →](Hardware/v2/README.md)** ·
**[How the V2 electronics work (German) →](Hardware/v2/ELEKTRONIK_V2_ERKLAERUNG.md)**

<br clear="right">

### V1: benchtop prototype

<img src="Hardware/v1/Images/PCB.png" alt="Hardware V1" width="420">

ESP32-S3, Infineon PROFET high-side switch for the motor, 5 WS2812B LEDs, 3 buttons, 15–32 V input, thermistor and
tacho input, break-off sections.

📖 **[Hardware V1 documentation →](Hardware/v1/README.md)**

Printed parts for the vacuum body (core, lid, dustbin) are in [Hardware/VAC_Printed_Parts](Hardware/VAC_Printed_Parts).

---

## CaznicOS

![CaznicOS: inputs, logic, outputs](docs/images/caznicos-graph.png)

CaznicOS is the firmware and configuration app for the V2 main board. What the vacuum does is a graph of modules
stored on the board: inputs (buttons, battery, sensors), logic (counter, delay, compare, map, gradient …) and outputs
(motor, brush, LED strip, display). The board runs it on its own; the app edits it live over USB or Bluetooth, keeps
several named configurations on the device and shows everything the board measures.

**Dashboard**: live values, the board with its connectors, and the settings of the active configuration.

![CaznicOS dashboard](docs/images/caznicos-dashboard.png)

**Configuration**: the module graph. Drag modules in, wire them up, and watch the values flow.

![CaznicOS configuration editor](docs/images/caznicos-editor.png)

**Settings**: the few values a user changes, chosen per configuration.

![CaznicOS settings](docs/images/caznicos-settings.png)

- Web app (Web Serial, Web Bluetooth) and desktop app (macOS, Windows) from one React code base
- The firmware core also runs in the app as WebAssembly: try a configuration in the simulator without a board
- Drivers for Qwiic / STEMMA QT devices as JSON files, and an MCP server in the desktop app for AI clients

📖 **[CaznicOS →](Firmware/CaznicOS/README.md)**

---

## Repository

```
osh-vacuum/
├── Hardware/
│   ├── v1/                     # Benchtop prototype board (V1)
│   ├── v2/                     # V2 electronics (KiCad 10)
│   │   ├── Main PCB/           # Control board, JLCPCB data in Production/
│   │   └── HMI PCB/            # Breakaway LED strips and buttons
│   ├── VAC_Printed_Parts/      # 3D-printed parts of the vacuum body
│   └── BOM_Hardware/
├── Firmware/
│   ├── CaznicOS/               # Firmware, simulator, web and desktop app for hardware V2
│   ├── osh-v2-test-firmware/   # Bring-up and component tests for hardware V2
│   ├── v1/                     # Firmware for hardware V1 (with React web interface)
│   └── v2/                     # Placeholder
└── docs/images/                # Pictures for this README
```

| Firmware | For | What it is |
|---|---|---|
| [CaznicOS](Firmware/CaznicOS/README.md) | Hardware V2 | Configurable firmware with web and desktop app |
| [osh-v2-test-firmware](Firmware/osh-v2-test-firmware/README.md) | Hardware V2 | Test firmware, backend and web UI for bring-up |
| [v1](Firmware/v1/README.md) | Hardware V1 | ESP32-S3 firmware with WiFi and React web interface ([setup](Firmware/v1/Setup.md)) |

## Quick start

**Hardware V2 with CaznicOS**
1. Order or build the boards: [Hardware V2](Hardware/v2/README.md), manufacturing data in each board's `Production/`
2. Build and run the app, then flash the board from it: [CaznicOS → Develop](Firmware/CaznicOS/README.md#develop)
3. Start from a ready configuration or build your own in the editor

**Hardware V1**
1. [Hardware V1](Hardware/v1/README.md)
2. [Build and flash the firmware](Firmware/v1/Setup.md), then build and upload the web interface

## Status

| | |
|---|---|
| Hardware V1 | Benchtop prototype |
| Hardware V2 | First batch ordered November 2026, in bring-up |
| CaznicOS | In development, runs on the V2 board and in the simulator |

All designs and firmware are provided as-is for development and testing.

## License

Hardware: **CERN Open Hardware Licence – Strongly Reciprocal (CERN OHL-S v2)**, full text:
[cern_ohl_s_v2.txt](https://gitlab.com/ohwr/project/cernohl/-/wikis/uploads/819d71bea3458f71fba6cf4fb0f2de6b/cern_ohl_s_v2.txt).
CaznicOS: MIT, see [Firmware/CaznicOS/LICENSE](Firmware/CaznicOS/LICENSE).

---

*More at [HackMD – Team Intuity](https://hackmd.io/@team-intuity) and [HackMD – hkienle](https://hackmd.io/@hkienle)*
