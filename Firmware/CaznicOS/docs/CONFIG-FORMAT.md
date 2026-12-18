# CaznicOS configuration format

A configuration is one JSON document that describes a node graph: which modules exist, how they are set and how their
ports are linked. This document describes format version 1 (`"caznic": 1`) as implemented by the device's parser and
validator (`graph/config.c`, `graph/validate.c`, `graph/resources.c`) and its store (`link/configs.c`).

The JSON Schema `schema/config-1.schema.json` covers the shape only. Node types, parameter values, links and resources
are checked against the device catalog by `graph.load` (also with `"dry": true`), `cfg.write` and
`caznic-tool check-config [--json] <file>...`, which all run the same code. The app mirrors the rules with the same
rule ids (`app/src/model/validate.ts`, parity corpus `sim/tests/corpus/`).

Contents: [Example](#example) · [Top level](#top-level) · [Nodes](#nodes) · [Driver nodes](#driver-nodes) ·
[Links](#links) · [Settings](#settings) · [Device menu](#device-menu) · [Validation](#validation) · [Limits](#limits) ·
[Compatibility](#compatibility) · [Storage on the device](#storage-on-the-device)

## Example

`configs/laser-input.json`: a VL6180X distance sensor sets the speed, TRIG toggles the motor.

```json
{
  "caznic": 1,
  "id": "laser-input",
  "name": "Laser Input",
  "note": "A VL6180X distance sensor sets the speed: the closer the hand, the faster. TRIG switches the motor on and off.",
  "nodes": [
    { "id": "trig", "type": "button", "params": { "button": "trig" }, "ui": { "x": 40, "y": 60 } },
    { "id": "run", "type": "toggle", "ui": { "x": 320, "y": 60 } },
    { "id": "laser", "type": "drv:vl6180x", "params": { "addr": "0x29" }, "ui": { "x": 40, "y": 260 } },
    { "id": "map", "type": "map_range", "params": { "in_min": 180, "in_max": 30, "out_min": 0, "out_max": 100 }, "ui": { "x": 320, "y": 260 } },
    { "id": "idle", "type": "fallback", "params": { "value": 0 }, "ui": { "x": 560, "y": 260 } },
    { "id": "smooth", "type": "smooth", "params": { "time_ms": 200 }, "ui": { "x": 780, "y": 260 } },
    { "id": "motor", "type": "motor", "ui": { "x": 1020, "y": 60 } },
    { "id": "leds", "type": "led_strip", "ui": { "x": 1020, "y": 320 } }
  ],
  "links": [
    ["trig.pressed", "run.trigger"],
    ["run.state", "motor.enable"],
    ["laser.distance", "map.in"],
    ["map.out", "idle.in"],
    ["idle.out", "smooth.in"],
    ["smooth.out", "motor.speed"],
    ["smooth.out", "leds.level"]
  ],
  "settings": [
    { "node": "map", "param": "in_min", "label": "Far distance (stop)" },
    { "node": "map", "param": "in_max", "label": "Near distance (full speed)" },
    { "node": "motor", "param": "max_speed", "label": "Maximum speed" }
  ]
}
```

`laser` claims the resource `i2c:-1:0x29` (main bus segment), `leds` claims `led:0+10` (the LED count is a hardware
value, 10 by default, see [Hardware values](#hardware-values)), `motor` claims `motor` and `trig` claims `btn:trig`.
The sensor output is invalid when nothing is in range; `fallback` then supplies 0.

## Top level

| Key | Required | Content |
|---|---|---|
| `caznic` | yes | Format version, the number `1`. |
| `id` | yes | `[a-z0-9-]{1,32}`. The file name on the device: `cfg.write` stores the document under this id. |
| `name` | yes | 1–40 characters, shown in the UI. |
| `note` | | Text of at most 200 characters, shown in the configuration list (`cfg.list` sends the first 80). |
| `i2c` | | `{ "speed": 400000, "mux": null }`, see below. |
| `nodes` | yes | List of node objects (may be empty). |
| `links` | yes | List of links (may be empty). |
| `settings` | | Parameters pinned to the Settings tab, in order. |
| `menu` | | The device menu: `false` turns it off; `{ "display": "<node id>" }` names the display it opens on. Without it the menu is on, on the first display that works. See [Device menu](#device-menu). |

Lengths of `name` and `note` count characters (Unicode code points), not bytes. The document is UTF-8 JSON of at
most 32 768 bytes. Any other key is ignored and kept (see [Compatibility](#compatibility)).

**`i2c`** (an object when present):

- `speed`: Qwiic bus clock in Hz, 50 000 – 1 000 000, default 400 000. The device runs the bus at this clock, lowered
  to the slowest `i2c.speed` declared by a driver used in the graph. A driver whose sequences only fit their time
  budgets at a faster clock gets an `i2c_speed` warning.
- `mux`: address of a PCA9546 multiplexer, 0x70–0x77, written as `"0x70"` (a number 112–119 is accepted too), or
  `null` / absent for none. The multiplexer address is then reserved, and driver nodes may set `mux_ch`.

## Nodes

```json
{ "id": "speed", "type": "levels", "params": { "levels": [30, 60, 100] }, "ui": { "x": 320, "y": 300, "label": "Speed" } }
```

| Key | Required | Content |
|---|---|---|
| `id` | yes | `[a-z][a-z0-9_]{0,15}`, unique in the document; `system` is reserved for the board itself. Links and settings refer to it. |
| `type` | yes | A native node type (`levels`, `motor`, …) or `drv:<driver id>`. Must exist in the device's catalog. |
| `params` | | Object of parameter values. Only values that differ from the default need to be written; a missing parameter takes its default. An unknown parameter name is an error. |
| `ui` | | Editor layout (`x`, `y`, `label`); ignored by the firmware, kept in the document. |

The node types, their ports and parameters are listed in `docs/NODES.md` (generated from the catalog; `catalog.get`
returns the same descriptors). Parameter values are checked against the descriptor:

| Parameter type | JSON value | Rules |
|---|---|---|
| `num` | number | Finite, within `min` / `max`. `step` and `unit` are hints for the editor. |
| `bool` | `true` / `false` | |
| `enum` | string or number | One of the option values (`options: [{v, label}]`). |
| `color` | `"#RRGGBB"` | Six hex digits, either case. |
| `text` | string | At most 32 bytes in UTF-8 (or the descriptor's limit; an accented letter takes two). On the device Latin-1 and Latin Extended-A (up to U+017F, `°` and `µ` included) are kept, the greek `μ` becomes `µ`, other characters `?`. |
| `num_list` | array | 1–8 numbers, each within `min` / `max`. |
| `addr` | `"0x44"` | One of the driver's addresses. `"0x44"`, `"0X44"`, the decimal string `"68"` and the number 68 are accepted; the device writes `"0x44"`. |
| `expr` | string | At most 160 characters; must compile with the identifiers the node offers (rule `expr`, with a column). |

## Driver nodes

A node of type `drv:<id>` is an instance of the driver `<id>` (bundled with the firmware or installed with
`drv.install`; `docs/DRIVERS.md`). Besides the driver's own parameters it has instance parameters:

| Parameter | Type | Default | Content |
|---|---|---|---|
| `addr` | `addr` | the driver's first address | I2C drivers: the address, one of the driver's `i2c.addr` list. Changing it rebuilds the graph. |
| `mux_ch` | `enum` | -1 | I2C drivers: multiplexer channel 0–3, or -1 for the main segment. Needs `i2c.mux` (rule `i2c_mux`). Rebuilds. |
| `cs` | `enum` | the driver's `spi.cs` | SPI drivers without a D/C line: the chip select, `"io10"` or `"io2"`. Rebuilds. |
| `screen1`…`screen4` | `enum` | `"lines"`, then `"none"` | Displays only: what each screen shows (DRIVERS.md "Displays"). |
| `labels1`…`labels4` · `icon1`…`icon4` | `text` · `enum` | `""` · `"warning"` | Displays only: a screen's labels, and its icon. |
| `decimals` | `enum` | -1 | Displays only: numbers with 0–3 decimals, or -1 as wired. |
| `text_size` | `enum` | 1 | Displays only: 1 small, 2 large. |

An I2C driver node claims the resource `i2c:<mux_ch>:<addr>`, for example `i2c:-1:0x44` on the main segment or
`i2c:2:0x44` behind channel 2, and the same for each `aux` address of the driver. A device on the main segment is
visible behind every channel, so a main-segment claim conflicts with the same address on any channel. 0x45 (the
on-board INA237) and the multiplexer address can never be claimed. A J40 driver node claims its chip select
(`spi:cs:io10` or `spi:cs:io2`) or the UART (`uart:j40`), and `pin:io2` when IO2 is a display's D/C line or the RS-485
direction. A configuration has at most 8 driver nodes (devices on Qwiic and J40 and code blocks together).

## Links

```json
["speed.value", "motor.speed"]
```

A link is a list of exactly two strings, `"<node>.<output port>"` then `"<node>.<input port>"`; each part has 1–16
characters. The first end must name an output, the second an input. An output may feed any number of inputs; an
input takes at most one link (rule `fan_in`). An unconnected input uses its port default (for some ports a parameter
of the node). A loop must pass through a `previous` (Previous value) or `remember` (Remember) node, the types whose
descriptor says `"breaks_loops": true`, which delay their value by one tick (rule `cycle`).

Port types must be equal or implicitly convertible (rule `type`):

| From → to | Conversion |
|---|---|
| same type | none |
| `num` → `bool` | true when ≥ 0.5 |
| `bool` → `num` | 1 or 0 |
| `num` → `text` | formatted with the source port's decimals and unit |
| `bool` → `text` | `ON` / `OFF` |
| anything else | not allowed (`color` only feeds `color`, `text` only `text`) |

An invalid value stays invalid through a conversion; as text it reads `--`.

## Settings

```json
{ "node": "speed", "param": "levels", "label": "Speed levels" }
```

Each entry pins one parameter to the app's Settings tab, in list order. `node` and `param` are required (rule
`format`) and must name an existing node and one of its parameters (rule `setting`); `label` is optional text. At
most 32 entries.

What a person changes in Settings is not written into the document: it is a **set value**, kept on the device beside
the configuration (`/cfg/<id>.values.json`) and used instead of the document's value while it fits the parameter.
Only parameters that change live can have one (no `rebuild`, no `hardware`, no `expr`). See PROTOCOL.md "Settings".

## Device menu

```json
"menu": { "display": "oled" }
```

With a display in the configuration that works (state ok), PLUS and MINUS held together for 2 s (without TRIG) open
the device menu on it, and close it again. It lists the settings that are a number, on/off or a choice (with their
labels), then *Bluetooth visible* (only when the Bluetooth mode is "button": a TRIG click makes the device visible for
2 minutes; the value shows On / Off), Info (battery, temperature, firmware) and Close. PLUS / MINUS move, a TRIG click
edits a value and confirms it, a held PLUS / MINUS repeats, a long MINUS goes back; 20 s without a press close it.
While it is open the motor and the actuators are off and the graph's Button nodes see the three buttons released.
A confirmed value becomes a set value (as from the Settings tab); the document does not change. It does not open
while the motor runs.

While PLUS and MINUS are held for the menu, their Button nodes fire no `long`, and the press the menu takes over ends
without `click`, `long` or `released`; `pressed` and `down` still react when the buttons go down (rule
`menu_buttons`). Without a display that works (none in the configuration, missing, failed, or `"menu": false`) the
chord does not open the menu, the buttons stay with the graph, and in Bluetooth's "button" mode the chord makes the
device visible for 2 minutes instead. A display that stops working while the menu is open closes it.

`"menu": false` turns it off; `{ "display": "<id>" }` chooses the display node (default, and when the named one does
not work: the first display that works). Anything else, `true` included, is a `format` error.

## Hardware values

Parameters marked `"hardware": true` in their descriptor (the motor's signal and timing, the LED count, NTC values)
describe the vacuum, not one configuration. The device keeps them in its **hardware profile** (`/sys/hardware.json`),
and a node that leaves such a parameter out runs with the profile's value, else the default. A document should therefore leave them out. When one is stored or activated, each hardware value it
carries moves into the profile if the profile has none for it, and is removed from the document if it equals the
profile; a differing value stays as this configuration's override.

## Validation

Every finding is an object `{rule, severity, node?, port?, param?, path?, col?, msg}`. `severity` is `error` or
`warning`; `col` is the 1-based column inside an expression. A document with errors is refused as a whole
(`invalid_graph`, with the list as `details`); warnings travel in the `problems` array of a successful result. A
response lists at most 32 entries.

| Rule | Severity | Raised when |
|---|---|---|
| `format` | error | Not JSON or not an object; larger than 32 768 bytes; `caznic` is not 1; `id`, `name` or `note` invalid; `i2c` not an object, `speed` out of range, `mux` not 0x70–0x77 or null; `nodes` / `links` / `settings` not lists; a node id invalid, `system` or duplicate; a node without `type`; `params` not an object; a setting without `node` or `param`; `menu` neither `false` nor an object with a string `display`. |
| `limits` | error | More than 64 nodes, 160 links, 32 settings or 8 driver nodes; LED pixels beyond 256 (highest `first + count`); more than 6 code blocks or 4 different code packages; a package that runs natively used twice. |
| `unknown_type` | error | The type is not in the catalog; for `drv:*` the driver is not installed. |
| `param` | error | An unknown parameter name, or a value of the wrong type, out of range, not an option or too long. |
| `expr` | error | An expression parameter does not compile (unknown identifier, syntax). |
| `port` | error | A link is not two `"node.port"` strings, or names a node, output or input that does not exist (not repeated for nodes of an unknown type). |
| `type` | error | The output's type cannot feed the input's type. |
| `fan_in` | error | An input has more than one link (reported once, at its first link). |
| `cycle` | error | A feedback loop without a `previous` or `remember` node (a type with `breaks_loops`); `node` names one node on the loop. |
| `resource` | error | A resource claimed twice, or the address 0x45 or the multiplexer address claimed. |
| `i2c_mux` | error | A driver node sets `mux_ch` but the configuration has no `i2c.mux`. |
| `setting` | error | A pinned setting names a missing node or parameter. |
| `unused_output` | warning | A node with outputs and no side effect has no outgoing link. |
| `no_motor` | warning | There is no `motor` node. |
| `motor_always_on` | warning | `motor.enable` is unconnected and `motor.speed` is fed by a constant. |
| `rail_budget` | warning | The drivers' declared `current_ma` add up to more than 250 mA on 3V3_EXT. |
| `menu_display` | warning | `menu.display` names no display node of the configuration (the menu then opens on the first display that works). |
| `menu_buttons` | warning | The menu is on, there is a display, and a PLUS or MINUS `button` node's `pressed` or `down` is linked: both react as soon as the buttons go down, so holding them for the menu runs that step too (use `click` or `long`, which the Button node holds back for the menu). One warning per link. |
| `i2c_speed` | warning | The bus (configured clock, lowered to the slowest device) is slower than a driver node needs to keep its sequences within their time budgets. |

Resources and their conflicts:

| Resource | Claimed by | Conflicts with |
|---|---|---|
| `motor`, `brush`, `statled`, `battery`, `ntc` | `motor`, `brush`, `status_led`, `battery`, `ntc` | the same name (one node each) |
| `btn:<button>` | `button` | the same button |
| `led:<first>+<count>` | `led_strip` | an overlapping pixel range |
| `i2c:<mux_ch>:<addr>` | I2C driver nodes | the same address on the same channel, or on any channel when one side is the main segment (-1) |
| `spi:cs:io10` · `spi:cs:io2` | SPI driver nodes | the same chip select; `spi:cs:io2` also conflicts with `pin:io2` |
| `uart:j40` | UART driver nodes | the same name (one UART module) |
| `pin:io2` | SPI displays (D/C), RS-485 UART drivers | `pin:io2` or `spi:cs:io2` |

## Limits

| Item | Limit |
|---|---|
| Document | 32 768 bytes |
| Nodes · links · settings | 64 · 160 · 32 |
| Driver nodes | 8 |
| Code blocks · different code packages | 6 · 4 |
| LED pixels | 256 |
| Configuration id · name · note | 32 · 40 · 200 characters |
| Node, port and parameter ids | 16 characters, `[a-z][a-z0-9_]*`; no node is called `system` |
| Node type | 31 characters |
| Text parameter · expression | 32 · 160 characters |
| `num_list` | 1–8 numbers |
| Stored configurations | 16 |

`hello.limits` reports the numbers the firmware was built with.

## Compatibility

- Within format version 1, changes are additive. Unknown keys (at the top level, in `i2c`, in nodes, in `ui` and in
  settings entries) are ignored by the device and kept in the document: `graph.get` returns them and `cfg.save`
  writes them back. Unknown parameter names, in contrast, are errors.
- A parameter missing from `params` takes its default, so documents written for an older firmware keep working when
  a node type gains parameters. A node type whose meaning must change gets a new type id instead.
- A structural change would introduce `"caznic": 2`. The firmware reports the versions it reads in `hello.cfg_formats`
  (now `[1]`).

## Storage on the device

| Path | Content |
|---|---|
| `/cfg/<id>.json` | A stored configuration. `cfg.write` stores the uploaded text as it is, unless it carried hardware values that leave the document (see [Hardware values](#hardware-values)): then it stores the device's compact print of what is left. `cfg.save` and `cfg.rename` store the device's compact print of the document (whitespace is not kept). |
| `/cfg/active` | The id of the active configuration, as plain text. |

- At most 16 configurations are stored (`storage` error beyond that).
- The built-in `default` is `configs/default.json`, compiled into the firmware. It is listed by `cfg.list`
  (`builtin: true`) and read by `cfg.read` until a document with the id `default` is stored, which replaces it. That
  stored `default` can be overwritten but not deleted; a factory reset brings the built-in one back.
- `cfg.activate`, `cfg.write` with `activate` and `cfg.save` change the active configuration and write
  `/cfg/active`. A preview (`graph.load`, `graph.param`) is never stored until `cfg.save`.
- A stored configuration is validated again whenever it is activated; one that refers to a removed driver then fails
  with `unknown_type`.
- At boot the device runs the stored active configuration (`default` when `/cfg/active` is missing or invalid). If it
  does not start, the built-in default runs and the boot note names the configuration and its first problem;
  `/cfg/active` is left unchanged. If the built-in default fails too, an empty graph
  (`{"caznic":1,"id":"empty","name":"Empty","nodes":[],"links":[]}`) runs with no active id. In safe mode the device
  boots the empty graph. See PROTOCOL.md, "Boot and safe mode".
