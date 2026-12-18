# CaznicOS drivers

A driver teaches CaznicOS one device: an I2C module on the Qwiic bus, or a module on the SPI bus or the UART of the
J40 expansion header. It is a single JSON file in `drivers/`; the device loads it, checks it,
compiles it and offers it as the node type `drv:<id>` in the editor. No firmware build is needed: drivers can be
installed at runtime from the app (Device panel → Drivers) and the bundled ones are compiled into the firmware image.

The same loader and interpreter run on the ESP32, in `caznic-tool` (CI) and inside the app (WebAssembly), so a file
that passes `caznic-tool check-driver` behaves identically everywhere.

Where the format cannot drive a device, or a block needs real computation, a custom block written in C can: see
[Code](#code).

Contents: [File layout](#file-layout) · [Ops](#ops) · [Byte templates](#byte-templates) ·
[Expressions](#expressions) · [Runtime behaviour](#runtime-behaviour) · [Displays](#displays) ·
[Test vectors](#test-vectors) · [The node type a driver becomes](#the-node-type-a-driver-becomes) ·
[Limits](#limits) · [Checking](#checking) · [Contributing a driver](#contributing-a-driver) ·
[Bundled drivers](#bundled-drivers) · [Actuators](#actuators) · [SPI and UART on J40](#spi-and-uart-on-j40) ·
[Native Qwiic drivers](#native-qwiic-drivers) · [Code](#code)

## File layout

```json
{
  "$schema": "../schema/driver-1.schema.json",
  "driver": 1, "id": "sht40", "version": "1.0.2",
  "name": "SHT40", "summary": "Temperature and humidity", "category": "sensor",
  "vendor": "Sensirion", "links": { "product": "https://www.adafruit.com/product/4885" },
  "i2c": { "addr": ["0x44"], "current_ma": 1 },
  "outputs": [
    { "id": "temperature", "name": "Temperature", "type": "num", "unit": "°C", "range": [-40, 125], "decimals": 1 }
  ],
  "detect": [ { "w": "89" }, { "wait": 10 }, { "r": 6, "to": "d" }, { "check": "crc8(d,0,2,0x31,0xFF) == u8(d,2)" } ],
  "init": [ { "w": "94" }, { "wait": 2 } ],
  "poll": { "every_ms": 500, "ops": [
    { "w": "FD" }, { "wait": 10 }, { "r": 6, "to": "d" },
    { "set": { "temperature": "-45 + 175 * u16be(d,0) / 65535" } }
  ] },
  "tests": [ { "name": "25 °C", "detect": ["w 89", "r 0F 2A 45 5B 13 6C"], "init": ["w 94"],
               "poll": ["w FD", "r 66 66 93 72 B0 DC"], "expect": { "temperature": [25, 0.01] } } ]
}
```

| Key | Required | Content |
|---|---|---|
| `driver` | yes | Format version, `1`. |
| `requires` | | Interpreter level the file needs (default 1). A device with a lower level refuses the file. Level 2 brought the `actuator` block, and an actuator must say `"requires": 2`. |
| `id` | yes | `[a-z][a-z0-9_]{1,23}`, equal to the file name. The node type is `drv:<id>`. |
| `version` | yes | Semantic version (`1.2.0`, `1.3.0-beta.1`). Bump it with every change. |
| `name` · `summary` | yes | Shown in the palette: name ≤ 24 characters, one functional line ≤ 60 characters. |
| `search` | | Up to 16 more words the block search finds the driver by, English and German (`["co2", "air quality", "luftqualität"]`), each ≤ 32 characters. |
| `info` | | A longer text about the block, beside `summary`. |
| `expert` | | `true`: the palette offers the block in expert mode only. |
| `category` | yes | `sensor`, `input`, `display`, `light`, `io` or `actuator` (the palette groups all drivers under "Devices"). `actuator` needs the `actuator` block. |
| `vendor` · `links` | | Free text; `links: { "product": url, "datasheet": url }`. |
| `i2c` · `spi` · `uart` | one of them | The module's bus, see below and [SPI and UART on J40](#spi-and-uart-on-j40). `i2c`: `addr`: selectable addresses as strings (`"0x44"`), the first is the default, at most 16. `aux`: further fixed addresses the device occupies (at most 4, claimed as resources). `speed`: highest bus clock the device supports (100 000 – 1 000 000 Hz, default 400 000; the bus runs at the slowest device of the graph). `current_ma`: typical supply current for the rail budget. `0x45` (the on-board current sensor) is never allowed. |
| `params` | | Parameters of the node: `num`, `bool`, `enum` (numeric `options`) or `color`, with the usual keys (`default`, `min`, `max`, `step`, `unit`, `options`, `info`, `setting`, `expert`, `hardware`, `show_if`). `"hardware": true` marks a fact about the vacuum that the device keeps in its hardware profile (CONFIG-FORMAT.md "Hardware values"). `"live": true` means a change runs `write` instead of re-running `init`. |
| `outputs` | | Output ports: `id`, `name`, `type` (`num`, `bool`, `color`), `unit`, `range`, `decimals`, `widget`, `info`, `expert`. |
| `inputs` | | Input ports: `id`, `name`, `type`, `default`, `expert`. Not allowed with `display`. |
| `safe` | | Value per input used while the input is invalid (unconnected source failed, `null`). Without it the last valid value is kept. |
| `vars` | | Numbers kept between runs: `{ "name": initial }`. |
| `detect` | | Short sequence that succeeds only on this device; the bus scan uses it to suggest drivers. Must not change the device's state. |
| `init` | yes | Runs after power-up, after a non-live parameter changed and whenever the device reappears. May be `[]`. |
| `poll` | | `{ "every_ms": n, "ops": [...] }`, n ≥ 10. Reads the device and sets outputs. |
| `write` | | `{ "min_ms": n, "ops": [...] }`. Runs when an input or a live parameter changed, at most every `min_ms`. |
| `deinit` | | Runs when the node leaves the graph (display off, outputs released). |
| `seq` | | Named sequences for `call`: `{ "pixels": [...] }`, at most 16. |
| `display` | | Display profile, see [Displays](#displays). |
| `actuator` | | The driver moves something: `{ "moves": "the relays", "safe": [templates] }`, see [Actuators](#actuators). |
| `dashboard` | | Composite dashboard widget: `{ "widget": "imu", "ports": { "pitch": "pitch", "roll": "roll" } }`. |
| `tests` | bundled: yes | Test vectors, see [Test vectors](#test-vectors). |

Names (parameter, port, var, local and buffer ids) follow `[a-z][a-z0-9_]{0,15}` and share one namespace per driver.
A parameter, port or var must not take a name of the parameters the node type adds: `addr`, `mux_ch`, `cs`,
`text_size`, `decimals`, `screen1`…`screen4`, `labels1`…`labels4` and `icon1`…`icon4`.

A `unit` (of a parameter or a port) is one the device knows, or none: `V`, `A`, `W`, `°C`, `rpm`, `mm`, `lx`, `hPa`,
`g`, `°/s`, `µT`, `°`, `s`, `ms`, `h`, `Hz`, `%`, `1/s`, `steps`, `ppm`. An I2C address (`addr`, `aux`, `at`) is a
string from `"0x03"` to `"0x77"`.

## Ops

A sequence is a list of ops. Each op is an object whose first key is the verb. Unknown keys are errors.

| Op | Example | Meaning |
|---|---|---|
| write | `{ "w": "F6" }` | One write transaction (I2C: START, bytes, STOP; SPI: chip select low, bytes). |
| read | `{ "r": 6, "to": "d" }` | Read 1–64 bytes into buffer `d`. |
| write-read | `{ "w": "2D", "r": 14, "to": "d" }` | Write, then read (I2C: repeated START; SPI: one transaction, zeros go out while reading). |
| aux address | `{ "w": "31 08", "at": "0x0C" }` | I2C: any bus op can address one of the declared `aux` addresses. |
| writes | `{ "writes": ["02 07 01", "02 08 01"] }` | Several write transactions (init tables). |
| D/C level | `{ "w": "2A", "dc": 0 }` · `{ "w": "00 00 00 9F", "dc": 1 }` | SPI with a D/C line: 0 command (default), 1 data; on `w`, `r`, `writes` and `x`. |
| full duplex | `{ "x": "9F 00 00 00", "to": "id" }` | SPI: one transaction, the bytes that came in while these went out land in `id`. |
| send | `{ "tx": "FF 01 86 00 00 00 00 00 79" }` | UART: send bytes; returns once they left the wire. |
| receive | `{ "rx": 9, "to": "r", "timeout_ms": 100 }` | UART: wait for 1–128 bytes, at most `timeout_ms` (default 100, ≤ 2000); fewer stops the sequence (code `timeout`, "no answer within 100 ms (2 of 9 bytes came)"). |
| receive a line | `{ "rx_until": "0A", "max": 64, "to": "line", "timeout_ms": 500 }` | UART: up to and with the end byte, or `max` bytes; without the end byte in time the sequence stops (code `timeout`). |
| drop | `{ "rx_flush": true }` | UART: drop bytes that came unasked (before a request). |
| wait | `{ "wait": 10 }` | Milliseconds (> 0, ≤ 2000), fractions allowed. |
| set | `{ "set": { "t": "u16be(d,0) / 100" } }` | Evaluate and assign, in the order written. A target is an output, a var, or else a local of this run. `nan` marks an output invalid. |
| check | `{ "check": "u8(id,0) == 0xB4", "else": "wrong chip id" }` | Stop the sequence with this message (code `check`) if false. |
| if | `{ "if": "u8(m,0) & 1", "then": [...], "else": [...] }` | Conditional. |
| until | `{ "until": "u8(s,0) & 4", "do": [...], "timeout": 50, "every": 2 }` | Run `do`, test, wait `every` ms (default 1), repeat until true. `timeout` (≤ 2000 ms) is mandatory; reaching it stops the sequence (code `timeout`). `every` is at most 1000 ms and not longer than `timeout`; the sequence's time budget counts `timeout` + `every`. |
| repeat | `{ "repeat": 12, "as": "k", "do": [...] }` | 1–64 times; the counter (0, 1, …) is the local `k` (a new local name, not an output or var). |
| call | `{ "call": "pixels" }` | Run a named sequence. It shares the caller's locals. No recursion. |
| fb | `{ "fb": { "prefix": "40", "chunk": 32 } }` | Displays: the whole framebuffer in chunks, each preceded by `prefix` (I2C: both required, `prefix` + `chunk` ≤ 64 bytes). On SPI `{ "fb": {} }`: pixel data with D/C high, no prefix, `chunk` optional (1–4096; none with `rgb565`). |
| fb_pages | `{ "fb_pages": { "cmd": "00 {0xB0 + page} 10 00", "prefix": "40", "chunk": 32 } }` | Displays: per 8-pixel page, `cmd` (with the local `page`), then that page's bytes in chunks, as `fb`. On SPI `cmd` goes with D/C low and the page with D/C high. |

Which ops a driver may use depends on its bus: I2C `w`, `r`, `writes`, `at`; SPI `w`, `r`, `writes`, `x`, `dc`; UART
`tx`, `rx`, `rx_until`, `rx_flush`. A NACK, a bus error or a bus timeout in any bus op stops the sequence. Nesting of `if`, `until`, `repeat` and `call`
is limited to four levels (a call counts as one level plus the depth of the called sequence).

On the ESP32 the whole milliseconds of a `wait` sleep on the 1 ms FreeRTOS tick and the rest is busy-waited, so a
`wait` never ends early; it may run a little longer when other tasks are busy.

## Byte templates

`w`, `writes`, `prefix` and `cmd` are byte templates: hex bytes separated by spaces, plus expressions in braces.

| Part | Bytes | Example |
|---|---|---|
| `0E` | one literal byte | `"0E 05"` |
| `{expr}` | the value's low byte | `"81 {contrast}"`, `"{0x41 + 2 * k}"` |
| `{expr:u16be}` · `{expr:u16le}` | two bytes | `"00 {conf:u16le}"` |
| `{expr:u32be}` · `{expr:u32le}` | four bytes | `"11 30 {pos:u32be}"` |
| `{crc:modbus}` | the Modbus RTU CRC of every byte before it, low byte first | `"{unit} 01 00 00 00 04 {crc:modbus}"` |

Values are truncated to integers; negative values wrap (`{-1}` is `FF`); `nan` gives `00`. A template produces
1–64 bytes. Errors point at the column inside the string.

## Expressions

The expression language is shared with the `expression` node (PLAN §5.5): double precision, `nan` for invalid values.

- Literals `1.5`, `1e-3`, `0x1F`, `true`, `false`, `nan`. Operators by precedence: `!` `~` unary `-` · `*` `/` `%` ·
  `+` `-` · `<<` `>>` · `<` `<=` `>` `>=` · `==` `!=` · `&` · `^` · `|` · `&&` · `||` · `?:`. Bit operators work on
  the value truncated to uint32. Division by zero gives `nan`.
- Decoding (buffer, offset): `u8` `s8` `u16be` `u16le` `s16be` `s16le` `u24be` `u24le` `s24be` `s24le` `u32be`
  `u32le` `s32be` `s32le`; `len(buf)`; `crc8(buf, offset, count, poly, init)` and `crc16(…)` (MSB first, as Sensirion and CCITT use them);
  `crc16r(…)` (reflected, LSB first: Modbus is `crc16r(r, 0, n, 0xA001, 0xFFFF) == u16le(r, n)`); `bits(x, lsb,
  count)`; `sx(x, bits)`.
  Reading past the bytes the last read delivered stops the sequence with code `range`.
- Math: `min` `max` `clamp(x, lo, hi)` `abs` `floor` `ceil` `round` `sqrt` `pow` `exp` `ln` `log10` `sin` `cos`
  `atan2` `deg` `rad` `isnan`. Color: `r(c)` `g(c)` `b(c)` (0–255), `rgb(r, g, b)`.
- Identifiers: parameters (enum = option value, bool = 0/1, color = 0xRRGGBB), inputs, outputs (their last value),
  vars, locals, buffers (only as the first argument of a decoding function), the `repeat` counter and `page`.

Locals start as `nan` on every run, vars keep their value, outputs keep their last value until set.

## Runtime behaviour

The io task schedules every driver node (PLAN §3.8, §5.4):

- **Start**: `init` runs when the node starts. If the device does not answer (NACK) the node is `missing` and `init`
  is retried every second; any other failure (`check`, `timeout`, `range`, …) makes it `error`, retried every 5 s.
  After a successful `init` the node is `ok`, `poll` runs at once and `write` runs once with the current inputs.
  SPI and UART have no acknowledge, so a J40 module's start runs `detect` (when there is one) before `init` and its
  first `poll` after it: a module that is not plugged in times out and stays `missing`.
- **Poll**: every `every_ms`. Outputs reach the graph after each successful run. One or two failures in a row keep
  the last values; the third makes the node `missing` (outputs invalid) and it starts over from `init` once the
  device answers again.
- **Write**: after an input changed (displays: after the content changed) or a live parameter changed, at most every
  `min_ms` (displays: `1000 / max_fps`). A failed write is retried.
- **Parameters**: a live parameter with a `write` sequence runs `write`; any other parameter re-runs `init`; `addr`
  and `mux_ch` rebuild the node.
- **Removal**: `deinit` runs when the node leaves the graph. A node kept across a configuration change (same id,
  type and structural parameters) keeps running without `deinit`/`init`.
- **Errors** are reported per node as `{seq, op, code, msg}`, e.g. `poll`, `poll/4`, `nack`,
  `no answer from 0x44`. `code` is one of `nack`, `bus`, `timeout`, `check`, `range`, `budget`.
- **Actuators** are held by safety, see [Actuators](#actuators).
- **Reach**: a driver reaches only its own address and its `aux` addresses (through its multiplexer channel); never
  0x45 or the multiplexer. A J40 driver reaches only its chip select (and IO2 as D/C) or the J40 UART. Each run
  executes at most 2000 ops (code `budget`). That bounds what it addresses, not what the device there does: one that
  sends bytes on SPI or the UART can command whatever is attached (see [Actuators](#actuators)).

## Displays

A driver with a `display` block drives a display, on I2C or on SPI with a D/C line:

```json
"display": {
  "width": 128, "height": 64, "layout": "pages", "max_fps": 10,
  "flush": [ { "w": "00 21 00 7F 22 00 07" }, { "fb": { "prefix": "40", "chunk": 32 } } ]
}
```

- `width` 8–256, `height` 8–128 (a multiple of 8), `layout` `"pages"`: the framebuffer has `width × height / 8` bytes,
  page-major, one byte = 8 vertical pixels with the LSB on top (SSD1306, SH1106, SH1107). `max_fps` 1–30 (default 10).
- `layout` `"rgb565"` (SPI with D/C only) drives a colour panel (ST7735, ILI9341) from the same monochrome picture:
  `fb` sends it row by row, top to bottom, two bytes per pixel (RGB565, high byte first), lit pixels in `fg`, the
  rest in `bg` (`"#FFFFFF"` and `"#000000"` by default). The flush sets the panel's window and starts its memory
  write first (`2A`, `2B`, `2C` on ST77xx); `fb` takes no `chunk`.
- `flush` sends the framebuffer, usually with `fb` or `fb_pages`. It runs only when the content changed, at most
  `max_fps` times per second, and once after `init`.
- The node shows up to four **screens** (proposal §3), drawn by the native screens service: `screen1`…`screen4`
  choose a type each (`lines` Four lines, `big` Big number, `number_bar` Number + bar, `bar` Bar, `two` Two numbers,
  `big_two` Big + two small, `rows` Three rows, `tiles` Four tiles, `gauge` Gauge, `trend` Trend, `icon` Icon + text,
  `battery` Battery, `fill` Number + fill; the list offers only the types that fit the display's height;
  `screen2`…`screen4` default to `none`). `labels<n>` gives a screen's labels (comma-separated), `icon<n>` the icon
  of Icon + text and Number + fill, `decimals` rounds numbers (−1: as wired), `text_size` is the text size of Four
  lines.
- Number + fill shows the icon and the number as big as they fit (the icon's lines drawn bolder), and instead of a
  bar the whole screen fills up from the left with `bar` %: everything under the fill is drawn inverted, dark on
  light. It is meant for values with a bottom and a top, such as the charge, the motor power or the suction level,
  not for readings like humidity or temperature. Without `bar` nothing fills; without a number it shows the percent.
- The node gets the standard display inputs (do not declare `inputs`): per screen four text slots and a bar (%):
  screen 1 `line1`…`line4` and `bar` (as before screens existed), screens 2–4 `s<n>_1`…`s<n>_4` and `s<n>_bar`;
  then `show` (the screen shown, 1–4; a screen that is not used shows screen 1) and `on` (default true). Each slot
  input has `show_if` (only the slots its screen's type uses are shown) and `names` (its name by the type: "Number",
  "Needle", "Line 1"), so the editor shows the inputs of the chosen screens only.
- The screens take 14 parameters: a display driver may declare at most 4 of its own (`contrast`, `flip`), and none
  named like a display input or parameter.
- The device menu (PLUS + MINUS held 2 s) opens on a display node, see CONFIG-FORMAT.md `menu`.

Four lines layout (rendered by the native `gfx` service in bitmap fonts drawn at their own pixel sizes, no scaling):

| Rule | Small (`text_size` 1) | Large (`text_size` 2) |
|---|---|---|
| Font | 5×7 in 6 × 8 pixel cells | proportional pixel font, 10-pixel capitals, 16-pixel lines |
| Line *k* (1–4) starts at row | 8 · (*k* − 1) | 16 · (*k* − 1); taller displays: a quarter of the height above the bar |
| Characters per line | width / 6 (21 on 128 px) | about 17 on 128 px (proportional) |
| Lines visible on 128×32 | 4 | 2 (`line1`, `line2`) |
| Lines visible on 128×64 | 4 (rows 32–63 free) | 4 |
| Lines visible on 128×128 | 4 (rows 32–127 free) | 4 rows of 32 pixels, in the biggest font in which every line fits (20- or 15-pixel capitals) |

- Text is left-aligned and clipped at the right edge. Latin-1 and Latin Extended-A (U+0020–U+017F: ä, á, ł, ő, ç, ß,
  µ …) are drawn with their accents; other characters show as `?`; `°` is supported.
- While `bar` is connected, a framed bar of `bar` % (clamped to 0–100) fills the bottom 6 pixel rows and covers
  whatever text is there (on 128×32 small text: the lower part of `line4`).
- `on` false blanks the display (the framebuffer is cleared and flushed; `deinit` usually switches the panel off).
- An unconnected or invalid line is empty.

## Test vectors

Every bundled driver carries test vectors: recorded bus transcripts with the expected outputs. CI runs them with the
real interpreter against a strict fake bus, and the simulator replays the first vector as a stand-in for the device
(its `detect` lines answer a scan, whenever it comes; `init` and `poll` answer the node).

```jsonc
{ "name": "25 °C, 50 %",                     // ≤ 40 characters
  "params": { "precision": 1 },              // parameter values (others: defaults)
  "inputs": { "color": "#FF8000" },          // input values for `write`
  "detect": ["w 89", "r 0F 2A 45 5B 13 6C"], // bus traffic of detect (a serial number with a valid CRC)
  "init":  ["w 94"],                         // bus traffic of init
  "write": ["w 0E 04 00 00 80 FF 00"],       // bus traffic of one write run
  "poll":  ["w FD", "r 66 66 93 72 B0 DC"],  // bus traffic of one poll
  "expect": { "temperature": [25.0, 0.01], "humidity": [50, 0.5], "alarm": false, "error": null },
  "safe":  ["w FD 10"] }                     // actuators: what the safe bytes send
```

- Phases run in the order `detect`, `init`, `write`, `poll`, `safe`; a phase without a transcript is skipped (`[]`
  means "no traffic").
- `w <bytes>`: the driver must write exactly these bytes (`??` matches any byte). `r <bytes>`: the device answers
  the next read with these bytes (the count must match the op). `w@0C …` / `r@0C …` address an aux address.
- A write-read is two lines: `w 2D` then `r …`. Waits do not appear; they run on a virtual clock.
- SPI: `c …` and `d …` are writes with D/C low and high (a driver with a D/C line must use them instead of `w`);
  `x …` is a full-duplex transaction, followed by `r …` with as many bytes, what came back.
- UART: `tx …` is what the driver sends, `rx …` what the device answers. An `rx` line with fewer bytes than the op
  waits for (or without its end byte) is a device that stops talking: the op times out. Dropping stale bytes has no
  line.
- Every line must be used and nothing may be left over. A mismatch reports the phase and line, for example
  `poll: line 2: expected "w FD", driver wrote FE`.
- `expect`: `[value, tolerance]` or a plain number (exact), `true`/`false`, or `null` (invalid). Outputs not listed
  are not checked.
- The first vector should start with `init`, so the simulator can replay the device from power-up, and carry `detect`
  when the driver has a detect sequence, so a scan in the simulator identifies the part as on the bench. Its `write`
  lines answer a device that replies to writes (a Modbus board), whatever the inputs.
- Record a transcript from a real device with `drv.test` and `trace: true` (the app offers "Copy as test vector").

## The node type a driver becomes

The loader generates the node type descriptor (`catalog.get`) from the file:

- `type` `drv:<id>`, `category` `device`, `source` `driver`, and a `driver` block with `id`, `version`, `kind` (the
  file's `category`), `vendor`, `links`, the bus as in the file (`i2c` with `addr`, `aux`, `current_ma`; or `spi`;
  or `uart`), for displays `display`, for actuators `actuator` (`moves`; the safe bytes stay on the device) and
  `commands: true` when an SPI or UART driver sends bytes (see [Actuators](#actuators)).
- Parameters: the driver's own, then `addr` (type `addr`, the file's addresses as options), `mux_ch` (enum −1 None,
  0–3 "Channel n"; only meaningful with a multiplexer in the configuration) and, for displays, the screen
  parameters (`screen1`…`screen4`, `labels1`…`labels4`, `icon1`…`icon4`, `decimals`, `text_size`).
  `addr` and `mux_ch` rebuild the node when changed; both are marked expert (the app's *On the bus* list fills them).
- J40 drivers have no `addr` or `mux_ch`. An SPI driver without D/C gets `cs` (enum `io10` / `io2`, the file's `cs`
  as default, expert, rebuilds the node): the J40 pin its chip select is wired to.
- Resources: `i2c:{mux_ch}:{addr}` and `i2c:{mux_ch}:0xNN` per aux address, so two nodes can never share a device.
  SPI: `spi:cs:{cs}`; with D/C `spi:cs:io10` and `pin:io2`. UART: `uart:j40`, and `pin:io2` with RS-485. IO2 as a chip
  select and IO2 as a pin exclude each other.
- `dashboard` as given; displays get `{ "widget": "display" }`.

## Limits

| What | Limit |
|---|---|
| File size | 16 KB |
| Addresses · aux addresses | 16 · 4 |
| Parameters · ports (inputs + outputs) · vars · locals | 16 · 24 · 16 · 16 |
| Buffers | 8, 256 bytes together, a read ≤ 64 bytes (a UART receive ≤ 128) |
| Ops (all sequences) · named sequences | 512 · 16 |
| Nesting (if, until, repeat, call) | 4 levels |
| `repeat` | 1–64 |
| `wait`, `until.timeout` · `until.every` | ≤ 2000 ms · ≤ 1000 ms |
| Worst-case duration: `detect` · `init` · `poll` · `write` · `deinit` · `flush` | 100 · 2000 · 150 · 100 · 100 · 100 ms |
| Op executions per run | 2000 |
| `poll.every_ms` | 10 – 60 000 |

The duration budget is checked when the file loads: waits, `until` timeouts (plus their body once), `repeat` counts
and every bus transaction, through calls. A transaction costs nine clocks per byte (8 bits and the ACK, address bytes
included) at the driver's `i2c.speed`, plus 100 µs for START, STOP and the driver call; framebuffer ops count every
chunk. An SPI transaction costs 30 µs plus 8 clocks per byte at `spi.hz` (an RGB565 frame: one transaction per
row). A UART send costs 50 µs plus the bytes at the baud rate (start, data, parity and stop bits); a receive costs
its whole `timeout_ms`, since a silent device makes it wait that long. A driver that could exceed a budget at its own
speed is refused.

For I2C drivers the loader also works out how slow the bus may run before a budget breaks (1 MHz, 400 kHz, 100 kHz, 50 kHz). When
another device in the graph slows the bus below that, the configuration gets the warning `i2c_speed` (it still runs;
the sequence just takes longer than its budget).

`expert: true` on a parameter or port hides it in the app's simple mode: raw axes, register masks, chip temperatures,
addresses. Every driver should still make sense with only its non-expert ports. An expert output that a link uses is
shown in simple mode as well, and a dashboard composite (the touchpad, the tilt view) may draw from expert outputs.

## Checking

```sh
sim/out/host/caznic-tool check-driver drivers/sht40.json     # loader + every test vector
sim/out/host/caznic-tool check-driver --json drivers/*.json  # machine-readable
npm run check:drivers                                        # what CI runs
```

`check-driver` prints each problem with its JSON pointer and, inside expressions and templates, the column:

```text
drivers/x.json: 2 errors
  /poll/ops/4/set/temperature:7  unknown name 'tempp'
  /init  worst case 2150 ms exceeds the 2000 ms budget of init at 400 kHz
```

`npm run check:drivers` (`tools/check-drivers.mjs`) builds the host tools and checks every file in `drivers/`:
the JSON Schema `schema/driver-1.schema.json`, the loader and all test vectors, `id` equal to the file name, a valid
version that is higher than in the base revision when the file changed (`--base <git ref>`, default `HEAD`), test
vectors present and, for non-display drivers, at least one with a non-empty `expect`. It also checks
`configs/*.json` against `schema/config-1.schema.json` and the device validator.

The schema is stricter than the device in two ways, so a typo shows in the editor and in CI: it refuses keys it does
not know (except in a parameter), and a `poll` or `write` without `ops`. The device refuses unknown keys only in `spi`,
`uart`, `actuator` and an op's own keys; elsewhere (the top level, `i2c`, `poll`, `write`, `display`, ports, test
vectors) it ignores them, and it takes a missing `ops` as no sequence.

## Contributing a driver

1. Copy the closest bundled driver (sensor: `sht40`, registers with banks: `icm20948`, ready polling: `lps33hw`,
   measurement across polls: `vl6180x`, inputs and outputs: `seesaw_neoslider`, display: `ssd1306_128x64`; on J40:
   SPI sensor `max31855`, UART request/response `mhz19`, SPI displays `ssd1306_spi_128x64` and `st7735_160x128`).
2. Edit it with the datasheet at hand; the `$schema` line gives completion in editors.
3. Validate in the app (Device panel → Drivers → "Load file"; works with the simulator) or with `check-driver`.
4. Test on the real part with `drv.test` (Drivers → Test). Copy the recorded transcript as a test vector and add
   the outputs you read as `expect`.
5. Open a pull request with the single file. Bump `version` whenever you change a released file.

## Bundled drivers

| File | Device | Outputs · inputs | Notes |
|---|---|---|---|
| `sht40` | Sensirion SHT40 | temperature, humidity | CRC-checked, high precision measurement. |
| `veml7700` | Vishay VEML7700 | lux | Gain automatic by default (Vishay's rule: raise the gain at ≤ 100 counts, with hysteresis, so ×1 and ×2 stay below 100 lx) or fixed; integration time 100 ms (both expert). 0.0042 lx/count at ×2 and 800 ms (datasheet rev. 1.8); Vishay's non-linearity correction (application note 84323, 2025) at ×1/8 and ×1/4. Settings change in shutdown; `init` waits for the first full integration; no value when saturated. |
| `lps33hw` | ST LPS33HW | pressure (hPa), temperature | Software reset polled until done, then 10 Hz continuous mode with block data update; values update only when new data is flagged. |
| `vl6180x` | ST VL6180X | distance (mm) | Loads ST's recommended settings when fresh out of reset. Non-blocking single-shot ranging: each poll (20 ms) collects a finished range and starts the next, so the io task never waits for the up to ~55 ms convergence; a range without result is restarted after 120 ms. Invalid when nothing is in range. |
| `icm20948` | TDK ICM-20948 | pitch, roll, ax…az, gx…gz, mx…mz, temperature | Pitch and roll from gravity (no fusion); the raw axes and the chip temperature are expert outputs. Digital low-pass at about 24 Hz for the 50 Hz poll. The magnetometer (AK09916, aux 0x0C, through bypass) runs at 100 Hz, entered via power-down; no value on magnetic overflow; its Y and Z axes point opposite to the accelerometer's. Ranges are expert parameters. |
| `mpr121` | NXP MPR121 | touched (mask), pad0…pad11 | Touch and release thresholds (expert); the mask is an expert output that feeds the dashboard's touchpad. The over-current flag (REXT) fails the poll, so the node resets the chip. |
| `seesaw_neoslider` | Adafruit NeoSlider | position % · color | Four pixels show `color`; `reverse` parameter. Full white draws far more than the typical current. Detected by its seesaw product code 5295, so a scan tells it from the encoder and the RGB matrix. |
| `seesaw_encoder` | Adafruit I2C rotary encoder | position (steps), button · color | Position counts from 0 at start, one step per detent; one pixel. Detected by its seesaw product code 4991. |
| `pcf8574` | NXP/TI PCF8574 | pin0…pin7 · low0…low7 | Quasi-bidirectional: `lowN` true pulls pin N low (LEDs, relays to GND); false releases it (input with weak pull-up). Pins read back on `pinN`. 100 kHz device: it slows the whole bus (a 128×64 frame then takes about 100 ms). |
| `st25dv16k` | ST ST25DV16K | field | Only the RF-field flag (a phone is near); no NDEF. Identity read from the system area at aux 0x57. While a phone exchanges data with the tag the chip does not acknowledge I2C, so single polls can fail. Not yet verified on hardware. |
| `ssd1306_128x64` | 1.3" OLED 128×64 | display | Live `contrast`, `flip`. |
| `ssd1306_128x32` | 0.91" OLED 128×32 | display | Live `contrast`, `flip`. |
| `sh1107_128x128` | 1.12" OLED 128×128 | display | Paged flush (`fb_pages`), max 5 frames per second. Waits 100 ms before display-on (power-on sequence). |
| `max31855` | Analog Devices MAX31855 (J40 SPI) | temperature, cold_junction, fault | K-type thermocouple, read-only 32-bit frame at 1 MHz. `detect` checks the reserved bits (an empty bus reads FF), and so does every poll: a module pulled out while running stops showing values (node error `check`, "no MAX31855 answers"). On a probe fault (open, short to GND or 3.3 V) the temperature is invalid and `fault` is true. |
| `pca9685_servo` | NXP PCA9685 servo board | · servo1…servo4 (°) | Actuator ("the servos"). 50 Hz (prescale 0x79), pulses from `min_ms` at 0° to `max_ms` at 180° (expert, live), angles clamped to 0–180. Safe bytes `FD 10`: every channel fully off, so the servos go limp. `detect` reads the sub-address registers (E2, E0 from power-on). Addresses 0x40–0x47 without 0x45. From power-on until `init` clears it, the chip also answers its ALLCALL address 0x70: a scan before then shows a device at 0x70 that is not there, and a PCA9546 multiplexer at 0x70 on the same segment is not recognised (both answer the multiplexer's test). Set the multiplexer to 0x71–0x77, or scan after the node has started (and again after the servo board lost power). |
| `modbus_relay4` | Modbus RTU relay board, 4 channels (J40 UART, RS-485, 9600 8N1) | on1…on4 · relay1…relay4 | Actuator ("the relays"). `unit` is the board's address. Write: function 0x0F (write coils), the echo checked with its CRC; poll every second: function 0x01 (read coils). Safe bytes: all coils off. Needs an RS-485 adapter with a pull-down on DE (IO2). |
| `mhz19` | Winsen MH-Z19B (J40 UART, 9600 8N1) | co2 (ppm) | Request "read CO₂" every 2 s, checksum-checked 9-byte answer. `abc` switches the automatic baseline correction (sent in `init`). Needs 3 minutes to warm up after power-on; 5 V supply (about 60 mA from 5V_EXT, so `current_ma` is 1), 3.3 V logic. |
| `ssd1306_spi_128x64` | 1.3" OLED 128×64 (J40 SPI, D/C on IO2) | display | As `ssd1306_128x64`, pixel data with D/C high at 8 MHz. J40 has no reset line: RST needs an RC reset (10 kΩ to 3.3 V, 1 µF to GND). |
| `st7735_160x128` | 1.8" colour TFT 160×128 (ST7735R, J40 SPI, D/C on IO2) | display | `rgb565` layout at 12 MHz, white on black, max 5 frames per second (a frame is 40 KB, about 30 ms). Software reset, sleep out, 16-bit colour, landscape (`flip` turns it). RST as above; LITE to 3.3 V. |

## Actuators

Servos, pumps, relays, motor controllers: a driver that moves something says so, and the device holds it whenever
the outputs are held (proposal §2.5).

```jsonc
"category": "actuator",
"actuator": { "moves": "the relays", "safe": ["{unit} 0F 00 00 00 04 01 00 {crc:modbus}"] },
"tests": [ { "name": "all off", …, "safe": ["tx 01 0F 00 00 00 04 01 00 3E 96"] } ]
```

- `moves` (3–40 characters) names what moves, as the arm switch says it: "Arming lets the motor, the brush and the
  relays move."
- `safe`: 1–4 byte templates the device itself sends to hold the actuator: a write on I2C and SPI (with D/C low, a
  command, on a driver with a D/C line: `c …` in the test vector), a send on the UART. They may use parameters only
  (no inputs, outputs or vars), so they are known before anything runs.
- An actuator says `"requires": 2`: a level-1 firmware ignores the `actuator` block it does not know and would run
  the driver with no hold, so it must refuse the file instead.
- An actuator needs a `write` sequence, is never a display, and needs a test vector with a `safe` transcript. It is
  installed (`drv.install`) and tested on a device (`drv.test`) only when its test vectors pass.
- **When it is held**: STOP, a protection fault, the boot, an unarmed preview, the device menu, a preview whose app
  has gone (until it comes back or the preview is dropped), and before sleep or a reset.
- **What holding does**: within one io cycle the safe bytes go out once and the node is `disarmed`. From then on
  every op that sends fails with code `refused`: I2C writes and write-reads that write more than one byte, every SPI
  transfer that writes bytes of its own (writes, write-reads, full-duplex), UART sends. Reads go on (an I2C read, an
  I2C write-read whose write is one byte, a register pointer; an SPI read, which clocks out zeros; a UART receive),
  so a poll that only reads keeps its outputs live. A poll that would send ends there: the node goes quiet and its
  outputs are invalid until the hold is over. No `init`, `write` or presence probe runs while held.
- **A hold that begins during a sequence** (STOP in the middle of `init`, `write` or a poll) ends it at its next
  transaction or `wait`, which stops waiting: nothing more of the sequence goes out, and the safe bytes follow at
  once. A transaction already under way finishes first, a UART receive up to its timeout.
- **Release**: the node starts again (`init`, then `write` with the current inputs), since the module may have been
  reset or moved by hand meanwhile.
- Removed from the graph, an actuator runs `deinit` and then sends its safe bytes; a held one sends only the safe
  bytes. After a failed start, and after three failed polls or writes before it starts over, it sends them too.
  `drv.test` ends with them (trace phase `safe`); a hold that begins during the test ends the run and the polls,
  and `deinit` is skipped.
- **What is promised**: no bytes leave after the cause, and the safe bytes go out. Nothing can promise that the
  module obeys them (a bus servo holds its last position unless told otherwise; that is the safe bytes' job). This
  is best effort at io priority, not the hard cut of the motor and brush rails, and the current limits do not see a
  module with its own supply.
- **Can command the attached device**: whatever a driver says it is, one that sends bytes on SPI or the UART can
  command whatever is wired to J40. The catalog marks it (`driver.commands`), and the app's install dialog says so
  and names the device.

## SPI and UART on J40

J40 is a 2×7 pin header next to the Qwiic ports (not fitted: solder one on). It carries 5V_EXT, 3V3_EXT, the SPI bus
(CS IO10 pin 5, SCK IO12 pin 6, MOSI IO11 pin 7, MISO IO13 pin 8), the Qwiic I2C lines, TX0 / RX0 (pins 11 and 12)
and IO2 (pin 13). All signals are unprotected 3.3 V logic.

```jsonc
"spi":  { "hz": 1000000, "mode": 0, "cs": "io10", "current_ma": 2 },    // a sensor; or "dc": "io2" for a display
"uart": { "baud": 9600, "format": "8N1", "port": "j40", "rs485": false, "current_ma": 60 }
```

| Key | Content |
|---|---|
| `spi.hz` | Clock, 100 kHz – 20 MHz (default 1 MHz). Flying leads rarely work above 10 MHz. |
| `spi.mode` | 0–3 (CPOL × 2 + CPHA), default 0. |
| `spi.cs` | Default chip select: `io10` or `io2` (the node's `cs` parameter can choose the other one). |
| `spi.dc` | `"io2"`: IO2 is the display's D/C line. The chip select is then IO10 and the display the only SPI device. |
| `uart.baud` | 1200 – 1 000 000. |
| `uart.format` | Data bits, parity, stop bits: `8N1` (default), `8E1`, `7E1`, `8N2` … |
| `uart.port` | `j40` (the only one: the motor owns J61's UART). |
| `uart.rs485` | IO2 drives an RS-485 transceiver's DE/RE, high while sending. IO2 floats at reset: give DE a pull-down. |
| `current_ma` | Typical current from 3V3_EXT, counted in the `rail_budget` warning with the Qwiic modules. A module that runs from 5V_EXT counts only what it takes from 3.3 V. |

- **The J40 UART and the debug console share the pads.** While a configuration runs a UART module (or `drv.test`
  or a raw `uart.xfer` uses the port) the pads belong to UART1 and the log console is off them; the device log still
  reaches the app (Device → Log). The app asks once before a configuration first takes the UART. The bootloader is
  silent, but at every boot and every wake from sleep (a reset too) the ROM's lines and the firmware's startup log
  reach the TX pad, and so does every log line while no node holds the UART: a module on it must tolerate them.
- Several SPI sensors share the bus on their own chip selects (IO10 and IO2); an SPI display takes IO2 for D/C and
  is the only SPI device.
- J40 has no reset or backlight pin: tie a display's RST to an RC reset and its backlight to 3.3 V.
- Raw access for exploring a module before its driver exists: `spi.xfer` and `uart.xfer` (PROTOCOL.md), in the app
  `spi_transfer` and `uart_transfer` (MCP). Both refuse a chip select, IO2 or the UART that a running module owns,
  and while STOP or a protection fault is latched they only read: whatever is wired there may be an actuator.

## Native Qwiic drivers

A device the declarative format cannot drive well is a native node type (`firmware/components/core/nodes/native/`,
one line in `node_list.def`). It describes its device in a `driver` block of its descriptor exactly like a generated
one (`id`, `version`, `kind`, `vendor`, `links`, `i2c.addr`, `i2c.current_ma`) and declares the same `addr` /
`mux_ch` parameters and `i2c:{mux_ch}:{addr}` resource, so the app's *On the bus* list, the address conflict check and
the `rail_budget` warning treat both kinds alike. Its node type is the plain id (no `drv:` prefix). An optional
`detect` hook in `node_type_t` tells the scan whether the device at an address is really this one (reads only);
`catalogHasI2cAddr` matches the address list.

| Type | Device | Inputs | Notes |
|---|---|---|---|
| `is31fl3741` | Adafruit 5201 RGB matrix 13×9 (Lumissil IS31FL3741), 0x30–0x33 by jumper | level % · color · text · on | Shows a bar (level, with a dimmed partial column), a colour (level dims it) or text: text that fits stands still (numbers like "23.5", "40 %", "21°" in a compact 3×5 font), longer text scrolls at 4/8/16 pixels per second. Adafruit's pixel map and BGR order with the rotated odd columns; `flip` turns the picture around. Brightness is a live setting. Started with reset, full scaling, the picture, global current 24 (16 mA per LED with the board's 2.2 kΩ R_ISET) and only then normal operation. Every frame is checked against 100 mA average and 250 mA for the busiest scan row and dimmed evenly if needed (full white: about 18 %). Only changed register rows are sent, at most 25 frames per second. Identified by its ID register (0xFC reads the address × 2), so a scan tells it from a NeoSlider at 0x30. Removed: software shutdown. |

## Code

A custom block is a driver or a logic block written in C (proposal §1). It is built to a small WebAssembly module,
and the device runs that module in a VM with fixed memory and a budget per call. Bundled, reviewed packages can be
compiled into the firmware instead. This section is the guide to read before writing one (`drivers_guide` with
section `code`); `sdk/examples/demo_counter` (a logic block) and `sdk/examples/demo_servo` (an I2C actuator) are the
worked examples, and [Examples](#examples) lists the larger ones.

### When to write code

Use the declarative format whenever it can drive the device. Its files are checked when they load (every sequence has
a proven worst-case duration), anyone can read what they send, and they need no compiler.

Write code when:

- the device needs computation the expressions cannot do: long or variable-length frames, packed or compressed data,
  a vendor's compensation formula with many terms, a state machine across many polls;
- a block computes something the graph's own blocks cannot: a filter, a counter with a text label, a decoder
  (`"bus": "none"`, category `logic`);
- a transfer needs more than 64 bytes (code takes 256 per direction).

What it costs:

- Nothing proves in advance what the code sends or how long it runs. The device enforces memory and time limits while
  it runs.
- A block with a bus can command the module it talks to: it decides itself what it sends there. The install dialog
  says so, and the person confirms every install of a code package.
- It needs a build (the desktop app or the command line), and a device or the simulator to check it.

### A package

```text
demo_counter/
  driver.json          the manifest (schema/package-1.schema.json)
  src/demo_counter.c   the code; more src/*.c and src/*.h are fine, no folders below src
  src/cz_ports.h       generated from driver.json; do not edit
  demo_counter.wasm    the module, generated and reproducible
  LICENSE*, README*    optional
```

- `src/cz_ports.h` defines `CZ_PACKAGE_ID`, `CZ_PACKAGE_VERSION`, `CZ_PERIOD_MS`, `CZ_NUM_IN`, `CZ_NUM_OUT`,
  `CZ_NUM_PARAM`, and one index per port and parameter in manifest order: `CZ_IN_<ID>`, `CZ_OUT_<ID>`,
  `CZ_PARAM_<ID>` (`<ID>` in upper case). The instance parameters `addr`, `mux_ch` and `cs` are not in it.
- Both generated files are checked in. The same manifest and sources always give the same module bytes, so CI builds
  again and compares (`caznic-driver build --check`).
- The bundle `<id>.czpkg` carries a package as one JSON file. The app keeps code packages in its library in this form,
  opens and exports them (Device panel → Drivers → "Load driver or package"), and sends them to the device:

```json
{ "czpkg": 1, "id": "demo_counter", "manifest": "<driver.json text, verbatim>",
  "files": { "src/cz_ports.h": "…", "src/demo_counter.c": "…" },
  "wasm": "<Base64 of the module>", "sha256": "<SHA-256 of the module, lower-case hex>" }
```

Bundle rules: file names are `src/<name>.c`, `src/<name>.h`, `LICENSE*` or `README*`; at most 64 files and 512 kB of
text; the module is at most 196 608 bytes; `sha256` equals the module's hash and the manifest's `code.wasm_sha256`;
the manifest's `id` equals `id`; writers sort `files`.

A device keeps `/drv/<id>.json` and `/drv/<id>.wasm`, not the sources. `drivers_get` returns the sources only when
this computer's library holds exactly the build the device runs.

### The manifest

`driver.json` points `$schema` at `schema/package-1.schema.json` and is at most 16 KB. `driver` (1), `id`, `version`,
`name`, `summary`, `search`, `vendor`, `links`, `dashboard` and `safe` work as in [File layout](#file-layout). These
keys differ:

| Key | Required | Content |
|---|---|---|
| `bus` | yes | `i2c`, `spi`, `uart` or `none` (a logic block). |
| `i2c` · `spi` · `uart` | with a bus | Exactly the object that matches `bus`, as in a driver file. SPI has no `dc`. None with `"none"`. |
| `category` | yes | `logic` exactly when `bus` is `none`; else `sensor`, `input`, `light`, `io` or `actuator` (never `display`). |
| `period_ms` | yes | Integer 10–60 000: how often `drv_poll` runs. |
| `write` | | `{ "min_ms": 0–60000 }`: `drv_write` runs at most this often (no ops). Without it, at every change. |
| `params` | | At most 16: the driver parameter types, plus text: `{ "type": "text", "default": "n=", "max_len": 8 }` (`max_len` 1–31). `"live": true` runs `drv_write` instead of restarting the block. |
| `inputs` · `outputs` | | Inputs `num`, `bool` or `color`; outputs also `text`. At most 24 together. |
| `actuator` | | `{ "moves", "safe" }` as in [Actuators](#actuators). Only with category `actuator` and a bus; then a test vector with a `safe` transcript is required. |
| `code` | yes | `{ "abi": 1, "wasm_sha256": "<64 lower-case hex digits>" }`. The build sets the hash; start with `""`. `"native": true` lets a bundled copy compile into the firmware; installed copies always run in the VM. |
| `tests` | yes | At least one test vector, see [Test vectors of code](#test-vectors-of-code). |

`requires`, `vars`, `detect`, `init`, `poll`, `deinit`, `seq` and `display` are refused ("… is not part of a code
package: its code does that"). The package id follows `[a-z][a-z0-9_]{1,23}`; port and parameter ids, their units
and the I2C addresses follow the driver rules, reserved names included.

### The C API

```c
#include "caznic_driver.h"  // sdk/include, ABI 1
#include "cz_ports.h"       // generated
```

A package defines these functions; the build exports them by name. They return `CZ_OK` (any value ≥ 0) or a negative
`CZ_ERR_*`.

| Function | Required | Runs |
|---|---|---|
| `int drv_detect(void)` | | At every start, before `drv_init`: `CZ_OK` when the device is the expected one, else `CZ_ERR_CHECK`. It leaves the device as it found it: it writes only what it needs to identify the chip and puts back what it changed. The bus scan never runs code. |
| `int drv_init(void)` | yes | At every start: when the node is created, after a parameter that is not `live` changed, after the node failed, and when a hold ends. |
| `int drv_poll(void)` | yes | Every `period_ms`. |
| `int drv_write(void)` | | When an input or a live parameter changed, at most every `write.min_ms`, and once after every start with the current inputs. |
| `void drv_stop(void)` | | The node leaves the graph: it is deleted, or a graph without it is loaded. A node that the new graph keeps goes on running. |
| `int drv_safe(void)` | | Actuators: right after the device sent the safe bytes. It may send. |

Every start makes a fresh instance in the VM, so static data starts from its initial values. A native build keeps its
globals across starts: set every static in `drv_init`, as `demo_counter` does.

The imports (module `cz`):

| Group | Imports |
|---|---|
| I2C | `cz_i2c_write(d, n)`, `cz_i2c_read(d, n)`, `cz_i2c_write_read(w, wn, r, rn)` (one transaction with a repeated start), `cz_i2c_aux(addr, w, wn, r, rn)` (an address from `i2c.aux`). |
| SPI | `cz_spi_transfer(tx, rx, n, flags)`: full duplex. `tx` NULL clocks out zeros, `rx` NULL drops what comes back. `CZ_SPI_KEEP_CS` leaves the chip select low until the next transfer without it, at the latest until the function returns. |
| UART | `cz_uart_write(d, n)`; `cz_uart_read(d, max, timeout_ms)` waits until `max` bytes arrived or `min(timeout_ms, 100)` ms passed and returns the bytes received (0 after a timeout); `cz_uart_available()`. |
| Inputs | `cz_in(p)`, `cz_in_bool(p)`, `cz_in_color(p)`, `cz_in_valid(p)`. |
| Outputs | `cz_out(p, v)` (NaN or infinity makes the output invalid), `cz_out_bool`, `cz_out_color`, `cz_out_text(p, s)` (cut to 31 bytes at a UTF-8 boundary), `cz_out_invalid(p)`. |
| Parameters | `cz_param(i)`: num, bool (0/1), color, enum (its value). `cz_param_text(i, buf, n)`: text parameters only; copies at most `n − 1` bytes and a terminator and returns the full length. |
| Time | `cz_micros()`, `cz_millis()`, `cz_delay_us(us)` (at most 20 000 µs per call). |
| Other | `cz_armed()` (false while the actuator is held), `cz_log(msg)`, `cz_store_get(key, buf, n)`, `cz_store_set(key, buf, n)`. |

Linked into every module from the SDK runtime (not imports): `cz_fmt`, `cz_vfmt` and `cz_logf` (printf-style:
`d i u x X c s f e g`, flags, width and precision; floats are printed exactly), `cz_alloc(n)` (8-byte aligned blocks
from the free part of memory, never freed, NULL when used up), `<string.h>` (`memcpy`, `memset`, `memmove`, `memcmp`,
`strlen`, `strcmp`, `strncpy`), `<math.h>` (float functions from musl, such as `sinf`, `sqrtf`, `powf`, `roundf`) and
`<stdlib.h>` (`abs`, `labs`, `llabs`, and `abort`, which traps). There is no malloc, no stdio and no other libc. Ports
and parameters are float32: compute in `float`.

**Return codes.**

| Code | Value | An import returns it when | A `drv_*` function returning it gives the node error |
|---|---|---|---|
| `CZ_OK` | 0 | it worked | none |
| `CZ_ERR_NACK` | −1 | the device did not acknowledge | `nack` |
| `CZ_ERR_BUS` | −2 | a bus error | `bus` |
| `CZ_ERR_TIMEOUT` | −3 | no answer in time | `timeout` |
| `CZ_ERR_REFUSED` | −4 | it would send while the actuator is held; an aux address not in `i2c.aux` | `refused` |
| `CZ_ERR_ARGS` | −5 | a length out of range; a bad store key | `check` |
| `CZ_ERR_CHECK` | −6 | | `check` |
| `CZ_ERR_RANGE` | −7 | | `range` |
| `CZ_ERR_UNSUPPORTED` | −8 | an import of another bus than the block's (every bus import of a logic block) | `check` |
| `CZ_ERR_NOSPACE` | −9 | the store is full | `check` |
| `CZ_ERR_NOT_FOUND` | −10 | no such store key | `check` |

`check` for any other negative value carries the number: `drv_poll returned -42`. A bus import checks, in this order:
the bus kind (`CZ_ERR_UNSUPPORTED`); the lengths (`CZ_ERR_ARGS`: 1–256 bytes per direction; a write-read writes
1–256 and reads 0–256; an aux transfer may leave one side empty, not both); the aux address (`CZ_ERR_REFUSED`); the
hold (`CZ_ERR_REFUSED`, see below).

**Traps.** These end the call at once (node error `trap`):

- a port or parameter index out of range, or of the wrong kind: `cz_in: no input 3`, `cz_out: no output 2 of this
  type`, `cz_param_text: no parameter 1 of this type` (`cz_param_text` on an enum, `cz_param` on a text parameter);
- a pointer, or a pointer plus length, outside the module's memory: `cz_i2c_write: pointer out of range` (pointer 0
  is NULL where an import takes NULL);
- a string not terminated within 256 bytes given to `cz_out_text` (`cz_log` cuts it; a store key gives
  `CZ_ERR_ARGS`);
- the code's own faults: an access outside memory, integer division by zero, `abort()`, an unreachable path, a stack
  overflow (the 16 KiB stack lies first in memory, so an overflow traps instead of overwriting data).

**Inputs and outputs.** `cz_in` returns the linked value while it is valid. While it is invalid, `cz_in` returns
the manifest's `safe` value, or without one the last valid value (at first the default). `cz_in_valid` says whether
the value is valid this tick. Outputs keep their value between calls and are invalid until first set.

**Log.** `cz_log` and `cz_logf` lines are cut to 95 bytes and control characters become `?`. Five lines can come at
once, then one per 200 ms; extra lines are dropped and counted. They reach the device log as `drv:<id> <node>: …`
and the `log` of `drv.test`.

**Store.** One small key/value store per package id, shared by its instances: keys of 1–15 characters `[a-z0-9_]`,
at most 32 keys and 1024 bytes of values. `cz_store_get` returns the value's full length and copies at most `n` bytes
(`CZ_ERR_NOT_FOUND` without the key); `cz_store_set` returns `CZ_ERR_NOSPACE` when the store is full (the old value
stays). The device writes it to `/kv/<id>.json` at most every 10 s and before sleep or a reboot, so a power cut can
lose the last 10 s. Installing a new version keeps it; `drv.remove` deletes it. Test vectors, `drv.check` and
`drv.test` use a scratch store that starts empty.

From `demo_counter` (the `fault` input that provokes failures is left out):

```c
static int s_count;

int drv_init( void ) {
  int32_t last;
  s_count = 0;  // set statics here: a native build keeps them across starts
  if ( (int)sizeof last == cz_store_get( "last", &last, sizeof last ) ) {
    cz_out( CZ_OUT_LAST, (float)last );
  }
  else {
    cz_out_invalid( CZ_OUT_LAST );
  }
  cz_logf( "%s %s started", CZ_PACKAGE_ID, CZ_PACKAGE_VERSION );
  return CZ_OK;
}

int drv_poll( void ) {
  char prefix[CZ_TEXT_MAX];
  char label[CZ_TEXT_MAX];
  s_count = cz_in_bool( CZ_IN_RESET ) ? 0 : s_count + 1;
  cz_param_text( CZ_PARAM_PREFIX, prefix, sizeof prefix );
  cz_fmt( label, sizeof label, "%s%d", prefix, s_count );
  cz_out( CZ_OUT_OUT, cz_in( CZ_IN_IN ) * cz_param( CZ_PARAM_GAIN ) );
  cz_out( CZ_OUT_COUNT, (float)s_count );
  cz_out_text( CZ_OUT_LABEL, label );
  cz_out_bool( CZ_OUT_EVEN, 0 == s_count % 2 );
  return CZ_OK;
}

void drv_stop( void ) {
  int32_t last = s_count;
  cz_store_set( "last", &last, sizeof last );
}
```

### Budgets

Each call has two budgets: the instructions it executes, and the time it spends inside imports (bus transfers,
`cz_delay_us`, waiting for the bus). Instructions are counted as WAMR's fast interpreter dispatches them: loads of
locals and constants fold into the next operation, so a simple counted loop costs about 6 per iteration.
`hello.code.budgets` states the budgets; the firmware of M23 has:

| Function | Instructions | Import time |
|---|---|---|
| `drv_detect` | 2 000 000 | 150 ms |
| `drv_init` | 20 000 000 | 2000 ms |
| `drv_poll` | 2 000 000 | 150 ms |
| `drv_write` | 2 000 000 | 150 ms |
| `drv_stop` | 500 000 | 100 ms |
| `drv_safe` | 500 000 | 100 ms |

A call over a budget ends at once with node error `budget` and the message `2000000 instructions` or
`import time over 150 ms`. `drivers_validate` (`drv.check`) reports what each function used across the test vectors,
and `drivers_test` (`drv.test`) what it used on the device (`use`: `insns` and `host_ms` per function). Time spent waiting
for the bus lock (another module on the same bus) is not charged; time the call loses to tasks of higher priority is,
so leave room. A native build has only the
import-time budget (it reports 0 instructions).

### When code fails

| What happens | Node error | Then |
|---|---|---|
| A function returns a negative code | `nack`, `bus`, `timeout`, `refused`, `range` or `check` | As with a declarative driver: three failed polls or writes in a row restart the node. |
| A trap | `trap` (the app says "crashed") | At once, see below. |
| A budget runs out | `budget` ("too slow") | At once, see below. |
| Three traps or budgets in a row | `stopped` ("stopped") | The node stays off. |
| The module cannot be loaded at a start (file missing, SHA-256 differs, memory short) | `invalid_driver`, `internal` or `unsupported`, with `op` `load` | The start is retried after 5 s. |

A trap or an exhausted budget in a start, a poll or a write does not count towards the three failures:

1. The node shows the error. `seq` is the function without `drv_` (`poll`), `op` the function (`drv_poll`), `msg`
   what happened (`cz_in: no input 3`, `2000000 instructions`).
2. An actuator gets its safe bytes from the device. `drv_safe` does not run: the instance is gone.
3. After 5 s the node starts again with a fresh instance (`drv_detect`, `drv_init`). The store is kept.
4. The third time in a row the node stops with code `stopped` and a message like
   `drv_write: 2000000 instructions, 3 times in a row`. Nothing of it runs until a new graph is loaded: an edit that
   rebuilds the graph (a node or a wire added or removed), sending the graph again, or activating a configuration. A
   successful poll resets the count.

### Timing

- A code function never runs in the io task. The io task posts it as a job to the `drvvm` task (priority 10, core 1,
  every 2 ms) and picks up the result in a later step; the simulator and `caznic-tool` run jobs inline. While a job of
  a node runs, no other function of that node starts, except the hold and the removal.
- Outputs reach the graph one tick after the call, or later. The editor says it for logic blocks: "updates every
  20 ms, one step behind".
- The `drvvm` task runs the jobs of all code blocks one after another. A block that uses its whole budget delays the
  others.
- `cz_delay_us` waits at least the time asked, at most 20 ms per call. Whole milliseconds sleep (other tasks run), the
  rest busy-waits. It counts fully as import time. In test vectors it advances the virtual clock instead.
- `cz_micros` and `cz_millis` are the device clock, or the virtual clock in test vectors.

### Actuators and the hold

A code actuator is held at the same moments as a declarative one (see [Actuators](#actuators)): STOP, a protection
fault, the boot, an unarmed preview, the device menu, a preview whose app has gone, and before sleep or a reset.

- **On hold**: the device marks the node held, sends the manifest's safe bytes itself from the io task, then runs
  `drv_safe` if the instance is alive and exports it. `drv_safe` may send (for example, put the chip to sleep).
- **While held**: the code cannot send. These imports still work: `cz_i2c_read`; `cz_i2c_write_read` and
  `cz_i2c_aux` when they read at least one byte after writing at most one (a register pointer); `cz_spi_transfer`
  with `tx` NULL; `cz_uart_read` and `cz_uart_available`. Every other bus import returns `CZ_ERR_REFUSED`, and
  `cz_armed()` is false. A poll that only reads keeps its outputs live; a poll that fails with `CZ_ERR_REFUSED` goes
  quiet until the hold ends. No `drv_init` or `drv_write` runs; a start refused while held is not an error.
  The check runs while the bus is locked for the transfer, so a send that is already under way goes out before the
  safe bytes, never after them.
- **Release**: the node starts again (`drv_detect`, `drv_init`, then `drv_write` with the current inputs).
- **A trap or a budget** sends the safe bytes at once (see [When code fails](#when-code-fails)).
- **Removal**: an idle actuator runs `drv_stop`, then the device sends the safe bytes; a busy or held one gets only the
  safe bytes. A hold that starts before that `drv_stop` runs refuses its sends as well, and sleep and resets wait
  until it is done.
- **`drv.test`**: a hold that starts during the test (STOP, link lost) refuses the code's sends and ends the polls;
  the test always ends with the safe bytes and then `drv_safe` (trace phase `safe`).
- **What is not covered**: a write-read with a one-byte write still goes out while held. On a module that takes a
  single byte as a command (a PCF8574 sets its pins with one byte; some sensors start a measurement), held code can
  still command it. An SPI read clocks out zero bytes. A chip select kept low with `CZ_SPI_KEEP_CS` keeps the SPI
  bus locked until the function returns, so safe bytes on SPI may wait that long. And while it is armed, code sends whatever it decides: the
  device limits time and memory, not what goes to the module. The catalog marks every package with a bus
  (`driver.commands`), and the install dialog says it in plain words, for example "Demo servo runs its own code and
  can command the module at I2C address 0x40, 0x41, 0x42, 0x43, 0x44, 0x46 or 0x47 on Qwiic: it decides itself what
  it sends there."

### Test vectors of code

**Driver packages** (a bus) use the keys of [Test vectors](#test-vectors); `expect` also takes strings for text
outputs. A vector runs:

1. `params` and `inputs` are set; the address is the first of `i2c.addr`.
2. `detect`: only when the vector has the key (it needs `drv_detect`).
3. `init`: always runs `drv_init`; its transcript is the key's value, or `[]` without the key.
4. `write`: when the key is present (it needs `drv_write`).
5. `poll`: one `drv_poll` when the key is present.
6. `expect` is checked.
7. `safe`: when the key is present: the device's safe bytes, then `drv_safe` if exported.

The clock is virtual and starts at 0; only `cz_delay_us` advances it. Each phase must use up its transcript. Imports
map to lines like this:

| Import | Lines |
|---|---|
| `cz_i2c_write` · `cz_i2c_read` | `w …` · `r …` |
| `cz_i2c_write_read` | `w …`, then `r …` when it reads |
| `cz_i2c_aux` | the same with the address: `w@0C …`, `r@0C …` |
| `cz_spi_transfer` | tx and rx: `x <tx>` then `r <rx>`; tx only: `w <tx>`; rx only: `r <n bytes>` |
| `cz_uart_write` | `tx …` |
| `cz_uart_read` | takes the next `rx` line (at most `max` bytes) and returns its length; an empty `rx` is a timeout |
| `cz_uart_available` | the length of the next line if it is `rx`, else 0; it takes nothing |

A line that does not match makes the import return `CZ_ERR_NACK` (I2C) or `CZ_ERR_BUS` (SPI, UART), and the vector
fails with the usual message (`poll: line 2: expected …`). From `demo_servo` (its `safe` lines are the device's safe
bytes `FD 10`, then `drv_safe`'s write):

```json
{ "name": "center",
  "detect": ["w 02", "r E2", "w 05", "r E0"],
  "init": ["w 00 10", "w FE 79", "w 00 20", "w 01 04"],
  "inputs": { "angle": 90 },
  "write": ["w 06 00 00 33 01"],
  "poll": ["w 00", "r 20"],
  "expect": { "mode1": 32 },
  "safe": ["w FD 10", "w 00 10"] }
```

**Logic blocks** (`"bus": "none"`) use steps:
`{ "name", "params"?, "steps": [ { "inputs"?, "after_ms", "expect"? } ] }`.

1. A fresh instance: params set, inputs at their defaults and valid, clock 0, an empty store. `drv_init` runs.
2. For each step: `inputs` are merged (`null` makes an input invalid). On the first step, and whenever an input
   changed, `drv_write` runs once if exported. Then, `after_ms / period_ms` times, the clock advances by `period_ms`
   and `drv_poll` runs. Then `expect` is compared.
3. `after_ms` is a whole multiple of `period_ms` (0 is allowed: a write without a poll). The steps of all vectors
   together run `drv_poll` at most 1000 times, so a check stays short.
4. A trap, an exhausted budget or a negative return fails the vector: `step 2: drv_poll: …`.

From `demo_counter` (`period_ms` 20):

```json
{ "name": "counts and scales", "params": { "gain": 2 }, "steps": [
  { "inputs": { "in": 1.5 }, "after_ms": 60,
    "expect": { "out": 3, "count": 3, "label": "n=3", "even": false, "writes": 1, "last": null } },
  { "inputs": { "reset": true }, "after_ms": 20, "expect": { "count": 0, "writes": 2 } },
  { "inputs": { "reset": false }, "after_ms": 40, "expect": { "count": 2, "label": "n=2", "even": true, "writes": 3 } }
] }
```

`expect` values: a number (exact), `[value, tolerance]`, a bool, a string, or `null` (invalid). `drivers_test` with
`as_test_vector` turns a run on the device into a vector (steps for a logic block).

### Building

The module is built by clang and wasm-ld from LLVM 21, themselves compiled to WebAssembly (`@yowasp/clang`), with
fixed flags: the same files give byte-identical modules in Node, the desktop app and every browser engine. The
toolchain (about 100 MB) loads on the first build; a first build takes a few seconds, later ones well under a second.

- **The desktop app**: `drivers_build` with `files` (`driver.json`, `src/*.c`, `src/*.h`, optional `LICENSE*` and
  `README*`) or the `id` of a library package. It returns `{ok, id, bytes, sha256, diagnostics, ms}`, or on failure
  `{ok: false, id, diagnostics, ms, log}` (the last 4000 characters of the compiler output). Diagnostics are clang's:
  `{file, line, col, severity, msg}`. A good build goes into the library as a bundle, so `drivers_validate`,
  `drivers_test` and `drivers_install` take its id. The browser app cannot build (`unsupported`: "Building needs the
  desktop app or `caznic-tool driver build`").
- **The command line**, with Node:

```sh
node sdk/bin/caznic-driver.mjs build <dir>             # writes src/cz_ports.h and <id>.wasm, sets code.wasm_sha256
node sdk/bin/caznic-driver.mjs build <dir> --check     # builds in memory and compares; writes nothing (CI)
node sdk/bin/caznic-driver.mjs bundle <dir> -o <id>.czpkg
node sdk/bin/caznic-driver.mjs unbundle <id>.czpkg -o <dir>
sim/out/host/caznic-tool driver build <dir>            # the build above, then driver check
sim/out/host/caznic-tool driver check <dir> [--json]   # manifest rules, module rules, vectors in the VM
sim/out/host/caznic-tool driver test <dir> [--backend wasm|native|both] [--json]
```

`build` edits only the hash value in `driver.json`. Exit codes are 0 (ok), 1 (problems) and 2 (usage). `driver test`
runs on every back end the tool has by default; `native` needs the package compiled in (configure with
`-DCAZNIC_NATIVE_EXTRA=<dir>`).

**Module rules.** The device refuses a module (`invalid_driver` at `/code`) that breaks one:

- the WebAssembly magic and version 1, at most 196 608 bytes (`module is N bytes, more than 196608`);
- no start function and no data-count section (`start function not allowed`, `data count section not allowed`), no
  export named `__post_instantiate`, no unknown or misordered section;
- exactly one memory of its own, 2 pages (128 kB) with min = max, not shared (`memory must be exactly 2 pages (min =
  max), not shared`);
- imports only the functions of module `cz` above, with their exact types (`unknown import cz.foo`,
  `import cz.in: wrong type`);
- exports `cz_abi`, `drv_init` and `drv_poll` (`missing export drv_init`), and the optional functions only with their
  types;
- no bulk-memory, reference-type or SIMD instructions (`memory.copy` would run as one instruction and defeat the
  budget);
- `cz_abi()` returns 1.

The SDK build produces such modules; a hand-made one must follow them too.

### The flow for an AI

1. Read this section (`drivers_guide {section: "code"}`). Section `schema` returns the driver file schema, not
   `package-1`: the manifest keys are in the table above.
2. Explore the module with the datasheet: `i2c_scan`, `i2c_transfer` (`spi_transfer`, `uart_transfer` on J40).
3. Write `driver.json` (with `"code": {"abi": 1, "wasm_sha256": ""}` and at least one vector) and `src/<id>.c`.
   `drivers_build {files}`; fix the diagnostics; build again.
4. `drivers_validate {id}`: the device or the simulator checks the manifest and the module and runs the vectors.
   Compare `code.use` with the budgets.
5. `drivers_test {id, addr}` (or `cs`; nothing for UART and logic) runs it on the real module. An actuator moves, so
   the person confirms first. Use `as_test_vector` to turn the run into a vector, add it to `tests`, and build again.
6. `drivers_install {id}`. The person confirms what the code can reach.
7. Add `drv:<id>` to the graph (`graph_add_node`) and check its outputs (`live_read`). The inspector shows the person
   how much of its budgets the block's polls and writes used over the last 10 s (`graph.status`, `code`).

Without the desktop app, build on the command line and give the bundle text to `drivers_validate`, `drivers_test` and
`drivers_install` (`bundle`), or open the `.czpkg` in the app.

### Limits

| What | Limit |
|---|---|
| Code packages · code blocks per configuration | 4 · 6 ("More than 4 code packages", "More than 6 code blocks"). Code blocks also count towards the 8 devices on Qwiic and J40. |
| Installed drivers on a device | 48, packages included |
| Module | 196 608 bytes. Keep it small: it is uploaded, stored and held in PSRAM (`demo_servo` is about 1 kB, `demo_counter` with `cz_fmt` about 11 kB). |
| Manifest | 16 KB |
| Memory per instance | 128 kB: a 16 KiB stack first, then the data, then the `cz_alloc` arena |
| The VM on the device | 4 MiB of PSRAM for all modules and instances; 5 modules and 7 instances (the running graph plus one check or test) |
| Bus transfer | 1–256 bytes per direction |
| `cz_delay_us` · `cz_uart_read` timeout | 20 ms · 100 ms per call |
| Text values | 31 bytes; text parameters `max_len` 1–31 |
| Log | 95 bytes per line; 5 at once, then one per 200 ms; `drv.test` keeps 16 lines |
| Store | 1024 bytes, 32 keys |
| Parameters · ports | 16 · 24 |
| `period_ms` · `write.min_ms` | 10–60 000 · 0–60 000 |
| Bundle | 64 files, 512 kB of text |
| Install | free storage for the module, the manifest and 8 KB more. A board with 4 MB flash has 896 kB of storage. |

### Back ends

| | VM (`wasm`) | Native (`native`) |
|---|---|---|
| What | Installed packages, run by WAMR 2.4.6 (fast interpreter with instruction metering) | Bundled, reviewed packages in `drivers/<id>/` with `"native": true`, compiled into the firmware (`native_packages.cmake`) |
| Budgets | Instructions and import time | Import time only (`insns` is 0) |
| A trap | Ends the call; the instance is discarded | The call is left with `longjmp`; the instance is discarded |
| Instances | As many as the limits allow | One per package (`<type> runs natively and can be used once`) |
| Static data | Fresh at every start | Kept across starts |

The same sources and the same imports serve both, so test vectors give the same results. Which one runs: a bundled
package runs natively when it is compiled in; an installed package runs in the VM when the firmware has one, else
natively when it is compiled in, else not at all (`unsupported`). A native package is ordinary firmware code: it is
reviewed like any native node, since nothing contains it. The firmware bundles `bno085` and `icm20948_fusion`
(M24); for comparing back ends, `caznic-tool` builds `sdk/examples` and `sim/tests/packages` natively with
`-DCAZNIC_NATIVE_EXTRA=<dir>`.

### The node type a package becomes

- `type` `drv:<id>`, `source` `driver`; `category` `custom` for a logic block (its own palette group), else `device`.
- The `driver` block as for a driver file, with `kind` the manifest's category (`logic` included), `actuator`
  (`moves`), `commands: true` for every package with a bus, and `code`: `{abi, backend, bytes, sha256, period_ms}`
  (`bytes` 0 and `sha256` "" for a native package).
- Parameters: the package's own, then `addr` and `mux_ch` (I2C) or `cs` (SPI), as for a driver file. A logic block
  has none of them.
- Resources as for a driver file, aux addresses included; a logic block takes none.
- `drv.list` marks packages with `code` (`wasm` or `native`) and `bytes`.

### Examples

- **`sdk/examples/pid`** is the reference for code logic: a PID controller to read next to the built-in *PID* block
  (`math_pid.c`), with the same parameters and behaviour (derivative on the measurement, anti-windup that stops the
  integral exactly at the limit, Min…Max, Reverse, "Output when off"). It takes dt from `cz_micros()` rather than the
  nominal period, so the gains keep their meaning per second when polls come late; the first poll after a start is P
  only, and a gap over 0.5 s starts the time base again. Its gains and limits are `live`: an empty `drv_write` (with
  `write.min_ms` 1000) keeps the integral when they change instead of restarting the block. The setpoint is an input
  only, because a package input cannot fall back to a parameter: wire a *Number* block for a fixed one. Seven logic
  vectors cover P, the integral, anti-windup, the derivative, Enable, invalid inputs and Reverse. 837 bytes, about 100
  instructions per poll.
- **`drivers/icm20948_fusion`** is the bundled driver example, compiled natively into the firmware. Every 10 ms it
  reads the ICM-20948's accelerometer and gyroscope and the AK09916 compass (aux 0x0C, through bypass), and a Madgwick
  filter fuses them into *Roll*, *Pitch* and a magnetic *Heading* (0–360°); the quaternion, the raw axes and a
  *Compass* flag are expert outputs, *Drift correction* is the filter gain β, and hard-iron offsets correct the
  compass. The first sample sets the orientation directly (gravity and the tilt-corrected compass); later ones
  integrate the gyroscope over the real time since the last one (`cz_micros`), correct roll and pitch with Madgwick's
  gravity step and, while the compass has a reading from the last 100 ms, turn the heading alone towards north (6-DOF
  otherwise): the compass reading, levelled by the estimate, gives the heading error, which is turned out about the
  vertical axis by at most 2β rad/s, the rate of Madgwick's step. The compass never tilts the estimate: in Madgwick's
  joint step its vertical part (44 µT in central Europe, against 20 µT level) let a disturbed reading tilt roll and
  pitch by up to 15° at rest. Whenever the board lies still for a second (1 ± 0.1 g, every rate within ±5 °/s and
  changing by less than 1 °/s), the mean rate becomes the gyroscope's offset, subtracted from then on (also from *gx*…
  *gz*); it is stored under `gyro_offset` when it moved by more than 0.1 °/s, at most every 10 minutes, and the next
  start begins with it, so the heading without a compass drifts only by what is left of the offset (an offset of
  1 °/s alone turned it 60° a minute). A steady turn slower than 5 °/s held for a whole second looks the same as an
  offset. Fusion belongs inside the driver that reads the sensor, not in a logic block over another driver's outputs,
  which would mix three unsynchronised rates. It replaces the declarative `icm20948` driver: the resource check
  refuses both on one chip. Nine vectors carry init and poll transcripts with the fused values they must give (the
  first also detect); a poll uses about 1 400 instructions and under 1 ms of bus time.
- **`drivers/bno085`** (BNO085, BNO080, BNO086) is a bundled code driver, compiled natively into the firmware. It is a
  small SHTP/SH-2 client of its own rather than CEVA's SH-2 library. `drv_detect` asks for the product ID; `drv_init`
  soft-resets the hub, waits for its reset message and enables a rotation report at the poll period (*Heading from*:
  the rotation vector with the magnetometer, or the game rotation vector without it). Packets longer than one
  256-byte transfer are read as continuations, and a malformed header fails the call instead of reading on. `drv_poll`
  keeps the last values when no report came, enables the report again when the hub's reset message shows up or after
  a second without reports, and fails after three seconds so the node restarts the hub. Its vectors show what
  transcripts of a stateful protocol look like: a full boot with a continued advertisement, a batched packet, a hub
  reset and an empty poll.
