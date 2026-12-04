# CaznicOS drivers

A driver teaches CaznicOS one device: an I2C module on the Qwiic bus, or a module on the SPI bus or the UART of the
J40 expansion header. It is a single JSON file in `drivers/`; the device loads it, checks it,
compiles it and offers it as the node type `drv:<id>` in the editor. No firmware build is needed: drivers can be
installed at runtime from the app (Device panel → Drivers) and the bundled ones are compiled into the firmware image.

The same loader and interpreter run on the ESP32, in `caznic-tool` (CI) and inside the app (WebAssembly), so a file
that passes `caznic-tool check-driver` behaves identically everywhere.

Contents: [File layout](#file-layout) · [Ops](#ops) · [Byte templates](#byte-templates) ·
[Expressions](#expressions) · [Runtime behaviour](#runtime-behaviour) · [Displays](#displays) ·
[Test vectors](#test-vectors) · [The node type a driver becomes](#the-node-type-a-driver-becomes) ·
[Limits](#limits) · [Checking](#checking) · [Contributing a driver](#contributing-a-driver) ·
[Bundled drivers](#bundled-drivers) · [SPI and UART on J40](#spi-and-uart-on-j40)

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
| `requires` | | Interpreter level the file needs (default 1). A device with a lower level refuses the file. |
| `id` | yes | `[a-z][a-z0-9_]{1,23}`, equal to the file name. The node type is `drv:<id>`. |
| `version` | yes | Semantic version (`1.2.0`, `1.3.0-beta.1`). Bump it with every change. |
| `name` · `summary` | yes | Shown in the palette: name ≤ 24 characters, one functional line ≤ 60 characters. |
| `search` | | Up to 16 more words the block search finds the driver by, English and German (`["co2", "air quality", "luftqualität"]`), each ≤ 32 characters. |
| `category` | yes | `sensor`, `input`, `display`, `light`, `io` or `actuator` (the palette groups all drivers under "Devices"). `actuator` needs the `actuator` block. |
| `vendor` · `links` | | Free text; `links: { "product": url, "datasheet": url }`. |
| `i2c` · `spi` · `uart` | one of them | The module's bus, see below and [SPI and UART on J40](#spi-and-uart-on-j40). `i2c`: `addr`: selectable addresses as strings (`"0x44"`), the first is the default, at most 8. `aux`: further fixed addresses the device occupies (at most 4, claimed as resources). `speed`: highest bus clock the device supports (100 000 – 1 000 000 Hz, default 400 000; the bus runs at the slowest device of the graph). `current_ma`: typical supply current for the rail budget. `0x45` (the on-board current sensor) is never allowed. |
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
`addr`, `mux_ch`, `cs` and `text_size` are reserved.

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
| until | `{ "until": "u8(s,0) & 4", "do": [...], "timeout": 50, "every": 2 }` | Run `do`, test, wait `every` ms (default 1), repeat until true. `timeout` (≤ 2000 ms) is mandatory; reaching it stops the sequence (code `timeout`). `every` must not be longer than `timeout`; the sequence's time budget counts `timeout` + `every`. |
| repeat | `{ "repeat": 12, "as": "k", "do": [...] }` | 1–64 times; the counter (0, 1, …) is the local `k` (a new local name, not an output or var). |
| call | `{ "call": "pixels" }` | Run a named sequence. It shares the caller's locals. No recursion. |
| fb | `{ "fb": { "prefix": "40", "chunk": 32 } }` | Displays: the whole framebuffer in chunks, each preceded by `prefix` (I2C). On SPI `{ "fb": {} }`: pixel data with D/C high, no prefix, `chunk` optional. |
| fb_pages | `{ "fb_pages": { "cmd": "00 {0xB0 + page} 10 00", "prefix": "40", "chunk": 32 } }` | Displays: per 8-pixel page, `cmd` (with the local `page`), then that page's bytes in chunks. On SPI `cmd` goes with D/C low and the page with D/C high. |

Which ops a driver may use depends on its bus: I2C `w`, `r`, `writes`, `at`; SPI `w`, `r`, `writes`, `x`, `dc`; UART
`tx`, `rx`, `rx_until`, `rx_flush`. A NACK, a bus error or a bus timeout in any bus op stops the sequence. Nesting of `if`, `until`, `repeat` and `call`
is limited to four levels (a call counts as one level plus the depth of the called sequence).

On the ESP32 the whole milliseconds of a `wait` currently run on the 1 ms FreeRTOS tick and can end up to 1 ms early
(`wait: 1` may be almost 0); the fraction below 1 ms is busy-waited exactly. Where a minimum matters, use a fraction
(`0.5`) for short delays or add 1 ms to longer ones.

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
  `battery` Battery; the list offers only the types that fit the display's height; `screen2`…`screen4` default to
  `none`). `labels<n>` gives a screen's labels (comma-separated), `icon<n>` the icon of Icon + text, `decimals`
  rounds numbers (−1: as wired), `text_size` is the text size of Four lines.
- The node gets the standard display inputs (do not declare `inputs`): per screen four text slots and a bar (%):
  screen 1 `line1`…`line4` and `bar` (as before screens existed), screens 2–4 `s<n>_1`…`s<n>_4` and `s<n>_bar`;
  then `show` (the screen shown, 1–4; a screen that is not used shows screen 1) and `on` (default true). Each slot
  input has `show_if` (only the slots its screen's type uses are shown) and `names` (its name by the type: "Number",
  "Needle", "Line 1"), so the editor shows the inputs of the chosen screens only.
- The screens take 14 parameters: a display driver may declare at most 4 of its own (`contrast`, `flip`), and none
  named like a display input or parameter.
- The device menu (PLUS + MINUS held 2 s) opens on a display node, see CONFIG-FORMAT.md `menu`.

Four lines layout (rendered by the native `gfx` service with a 5×7 font in 6 × 8 pixel cells):

| Rule | Small (`text_size` 1) | Large (`text_size` 2) |
|---|---|---|
| Line *k* (1–4) starts at row | 8 · (*k* − 1) | 16 · (*k* − 1) |
| Characters per line | width / 6 (21 on 128 px) | width / 12 (10 on 128 px) |
| Lines visible on 128×32 | 4 | 2 (`line1`, `line2`) |
| Lines visible on 128×64 | 4 (rows 32–63 free) | 4 |
| Lines visible on 128×128 | 4 (rows 32–127 free) | 4 (rows 64–127 free) |

- Text is left-aligned and clipped at the right edge; characters outside ASCII 0x20–0x7E show as `?`; `°` is supported.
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
| Addresses · aux addresses | 8 · 4 |
| Parameters · ports (inputs + outputs) · vars · locals | 16 · 24 · 16 · 16 |
| Buffers | 8, 256 bytes together, a read ≤ 64 bytes (a UART receive ≤ 128) |
| Ops (all sequences) · named sequences | 512 · 16 |
| Nesting (if, until, repeat, call) | 4 levels |
| `repeat` | 1–64 |
| `wait`, `until.timeout` | ≤ 2000 ms |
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
| `max31855` | Analog Devices MAX31855 (J40 SPI) | temperature, cold_junction, fault | K-type thermocouple, read-only 32-bit frame at 1 MHz. `detect` checks the reserved bits (an empty bus reads FF). On a probe fault (open, short to GND or 3.3 V) the temperature is invalid and `fault` is true. |
| `pca9685_servo` | NXP PCA9685 servo board | · servo1…servo4 (°) | Actuator ("the servos"). 50 Hz (prescale 0x79), pulses from `min_ms` at 0° to `max_ms` at 180° (expert, live), angles clamped to 0–180. Safe bytes `FD 10`: every channel fully off, so the servos go limp. `detect` reads the sub-address registers (E2, E0 from power-on). Addresses 0x40–0x47 without 0x45. |
| `modbus_relay4` | Modbus RTU relay board, 4 channels (J40 UART, RS-485, 9600 8N1) | on1…on4 · relay1…relay4 | Actuator ("the relays"). `unit` is the board's address. Write: function 0x0F (write coils), the echo checked with its CRC; poll every second: function 0x01 (read coils). Safe bytes: all coils off. Needs an RS-485 adapter with a pull-down on DE (IO2). |
| `mhz19` | Winsen MH-Z19B (J40 UART, 9600 8N1) | co2 (ppm) | Request "read CO₂" every 2 s, checksum-checked 9-byte answer. `abc` switches the automatic baseline correction (sent in `init`). Needs 3 minutes to warm up after power-on; 5 V supply, 3.3 V logic. |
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
- `safe`: 1–4 byte templates the device itself sends to hold the actuator: a write on I2C and SPI, a send on the
  UART. They may use parameters only (no inputs, outputs or vars), so they are known before anything runs.
- An actuator needs a `write` sequence, is never a display, and needs a test vector with a `safe` transcript. It is
  installed (`drv.install`) and tested on a device (`drv.test`) only when its test vectors pass.
- **When it is held**: STOP, a protection fault, the boot, an unarmed preview, the device menu, a preview whose app
  has gone (until it comes back or the preview is dropped), and before sleep or a reset.
- **What holding does**: within one io cycle the safe bytes go out once and the node is `disarmed`. From then on
  every op that sends fails with code `refused`: I2C writes, SPI writes and full-duplex transfers, UART sends.
  Reads go on (an I2C or SPI write-read is a read), so a poll that only reads keeps its outputs live. A poll that
  would send ends there: the node goes quiet and its outputs are invalid until the hold is over. No `init`, `write`
  or presence probe runs while held.
- **Release**: the node starts again (`init`, then `write` with the current inputs), since the module may have been
  reset or moved by hand meanwhile.
- Removed from the graph, an actuator runs `deinit` and then sends its safe bytes; a held one sends only the safe
  bytes. After three failed polls or writes, before it starts over, it sends them too. `drv.test` ends with them
  (trace phase `safe`).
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
| `current_ma` | Typical current from 3V3_EXT, counted in the `rail_budget` warning with the Qwiic modules. |

- **The J40 UART and the debug console share the pads.** While a configuration runs a UART module (or `drv.test`
  or a raw `uart.xfer` uses the port) the pads belong to UART1 and the log console is off them; the device log still
  reaches the app (Device → Log). The app asks once before a configuration first takes the UART. The bootloader is
  silent, but the ROM prints a few lines at every reset (and a wake from sleep is a reset): a module on the UART must
  tolerate them.
- Several SPI sensors share the bus on their own chip selects (IO10 and IO2); an SPI display takes IO2 for D/C and
  is the only SPI device.
- J40 has no reset or backlight pin: tie a display's RST to an RC reset and its backlight to 3.3 V.
- Raw access for exploring a module before its driver exists: `spi.xfer` and `uart.xfer` (PROTOCOL.md), in the app
  `spi_transfer` and `uart_transfer` (MCP). Both refuse a chip select, IO2 or the UART that a running module owns.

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
