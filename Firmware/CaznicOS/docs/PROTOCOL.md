# CaznicOS link protocol

This document describes the line protocol between a CaznicOS device and an app or tool, protocol version 1
(`hello.proto` = 1), as implemented in `firmware/components/core/link/`. It is the same over USB, Bluetooth and the
simulator; the last section explains what a platform must provide to run the core.

Contents: [Framing](#framing) · [Requests and responses](#requests-and-responses) ·
[Sessions and control](#sessions-and-control) · [Errors](#errors) · [Commands](#commands) ·
[Transfers](#transfers) · [Telemetry](#telemetry) · [Events](#events) · [Preview](#preview) ·
[Boot and safe mode](#boot-and-safe-mode) · [I2C devices and hot plug](#i2c-devices-and-hot-plug) ·
[Simulator](#simulator) · [Versioning](#versioning) · [Porting](#porting)

## Framing

- A message is one line of UTF-8 JSON terminated by `\n`. A line is at most **2048 bytes including the newline**
  (`limits.line`). A `\r` before the newline is removed.
- The device ignores every line that does not start with `{` (the ESP32 ROM prints text on USB after a reset).
- A request line that starts with `{` but is longer than 2048 bytes is discarded and answered with
  `{"ok":false,"err":{"code":"too_large",…}}` (without `req`: the line was not parsed).
- Transports: **USB** is the USB-Serial-JTAG port of the ESP32-S3, a plain byte stream. **Bluetooth** is the Nordic
  UART Service (service `6e400001-b5a3-f393-e0a9-e50e24dcca9e`, RX `…0002…` written by the app, TX `…0003…` notified
  by the device), one connection, preferred ATT MTU 247; the device sends notifications of MTU − 3 bytes and both
  sides reassemble lines at `\n`. The **simulator** uses stdin/stdout or TCP (see [Simulator](#simulator)) and appears
  to the core as the USB link.
- Both links may be connected at once; each has its own session, receive buffer and send queues.

The device queues output per link with fixed priorities. A higher queue is always emptied first; lines are written
whole, so frames never interleave.

| Priority | Content | Queue per link | When full |
|---|---|---|---|
| 1 | Responses | 8 kB | the line is dropped and counted |
| 2 | Events (`evt`) | 4 kB | the line is dropped and counted |
| 3 | `sys` frames, `led` and `disp` mirrors | 4 kB | the line is dropped and counted |
| 4 | `val` frames | one slot | a new `val` frame is not built while the previous one waits: dropped, never queued |

Output for a link that is not connected is discarded. Received bytes go into a 4 kB ring per link; bytes that do not
fit are lost.

## Requests and responses

```jsonc
// request: "cmd" names the command, "req" is chosen by the client and echoed; arguments sit beside them
{ "req": 12, "cmd": "graph.param", "node": "motor", "param": "max_speed", "value": 80 }
// success: "r" is an object (drv.list: an array)
{ "req": 12, "ok": true, "r": { "g": 7 } }
// failure: stable code, English message, optional details
{ "req": 12, "ok": false, "err": { "code": "invalid_graph", "msg": "Maximum speed must be between 10 and 100",
  "details": [ { "rule": "param", "severity": "error", "node": "motor", "param": "max_speed", "msg": "…" } ] } }
```

- `req` is echoed as a number. If it is missing or not a number, the response has no `req`. Clients should use
  increasing unsigned integers (the app uses uint32).
- A line that starts with `{` but is not a JSON object gets `bad_json` (without `req`). A request without `cmd` gets
  `bad_args`, an unknown command `unknown_cmd`.
- Arguments not listed for a command are ignored. A wrong type or a number out of range gives `bad_args` with a
  message naming the argument (`"hz" must be a number from 0 to 50`).
- Requests of one link are handled one after another in arrival order (up to eight per link step, every 5 ms); each
  response is queued before the next request is read, so responses arrive in request order. The device does not
  enforce a limit on requests in flight; its buffers are sized for `limits.in_flight` = 4.
- A result that would not fit one line is replaced by a `too_large` error (with `req`). Commands that return lists keep
  them within one line by cutting them and adding `"truncated": true`.

## Sessions and control

- **Any request starts a session** on its link (not only `hello`) and keeps it alive. A session ends after **3 s
  without a request** or when the transport reports a disconnect (USB host gone; Bluetooth disconnected or TX
  notifications off). The app sends `ping` whenever it has sent nothing for a second, also while answers are still
  outstanding.
- When a session ends, the device drops that link's subscription and its queued input and output, releases all
  virtual button presses and **all** overrides (of every link), and logs `USB link lost` / `Bluetooth link lost`. If
  the link held control, or no other session remains, an unsaved preview reverts after 10 s (see [Preview](#preview)).
- A session that ended, by silence or by a disconnect, is **told so at its next request**: before that request's
  response the link receives `{"t":"evt","k":"session","what":"expired"}` (once; not when the next request is
  `hello`). After a disconnect this matters because USB reports one for a few missing start-of-frame packets while the
  host keeps the port open, so the app may not have noticed it; a real new connection starts with `hello` anyway. The new session has no control and no subscription: the app answers with
  `hello` (with control, if it held it) and `sub.set`; within the 10 s an unsaved preview stays.
- **Control.** `hello` with `"control": true` gives the link control; the previous holder receives
  `{"t":"evt","k":"session","what":"control_lost"}`. A `hello` without `control` (or with `false`) leaves control
  where it is: a link that holds control keeps it. Commands marked **C** below are refused with `busy` ("Another app
  has control of the device") when another link holds control; **while no link holds control they are accepted from
  any link**. Control ends with the session.

## Errors

| `code` | Returned when |
|---|---|
| `bad_json` | The line is not a JSON object (no `req` in the response). |
| `unknown_cmd` | `cmd` is not a command of this build (`sim.*` exist only in the simulator). |
| `bad_args` | An argument is missing, of the wrong type or out of range; also a transfer chunk out of order, a handle used for the wrong direction, an `xfer.put` size above 196 608 or a `sha256` that is not 64 lower-case hex digits, `wasm` with a declarative driver, a code package without a valid `wasm` handle. `msg` names the argument. |
| `busy` | Another link has control; both transfer slots hold unfinished uploads; `graph.param` while a new graph waits for its first tick; more than 16 overrides; simulator tables full. |
| `not_found` | No such configuration, driver, node, port, parameter or transfer handle; no graph running. |
| `exists` | `cfg.rename` to an id in use; `drv.install` of a version not newer than the registered one without `force`. |
| `in_use` | `cfg.delete` of the active configuration; `drv.remove` of a driver the running graph uses; `i2c.xfer` / `drv.test` on an address a running node owns; `spi.xfer`, `uart.xfer` / `drv.test` on a chip select, IO2 or the J40 UART a running node owns. |
| `too_large` | A request line over 2048 bytes; a result that does not fit one line; `xfer.data` beyond the announced size; a download over 256 kB; an upload larger than the consuming command takes ("Larger than this command takes (16384 bytes)"; the slot is freed). |
| `crc` | A staged upload does not match its CRC (the slot is freed; send it again). |
| `expired` | A transfer handle that existed but is gone: 30 s without access, consumed, dropped or evicted. |
| `invalid_graph` | Validation failed. `details` is the problem list (see CONFIG-FORMAT.md); `msg` is the first problem's text. |
| `invalid_driver` | A driver file does not load. `details` is a list of `{rule: "driver", severity, path, col?, msg}`. For a code package also a module whose SHA-256 differs from `code.wasm_sha256` (path `/code/wasm_sha256`) or that the VM refuses (path `/code`, `msg` the reason, e.g. `start function not allowed`). |
| `i2c` | A raw bus transaction failed. `details` is `{code: "nack" \| "bus" \| "timeout", addr: "0x44"}`. |
| `bus` | A raw transfer on J40 failed: `spi.xfer`, or `uart.xfer` when the port fails (a device that does not answer in time is a result, not an error); `drv.test` of a UART driver when the J40 UART cannot be opened. `msg` names the cause. |
| `timeout` | `spi.xfer` did not get the SPI bus or finish the transaction in time. |
| `refused` | A safety or ownership rule: writing the INA237 (0x45) or the multiplexer, a raw `i2c.xfer`, `spi.xfer` or `uart.xfer` that sends while STOP or a protection fault is latched, `drv.test` of an actuator while actuators are held, deleting or re-keying `default`, removing a bundled driver. |
| `storage` | File system error, store full (16 configurations, 48 drivers), not enough room for a code package ("Not enough storage: 213000 bytes needed, 180000 free"), or settings applied but not stored. |
| `unsupported` | A code package on a firmware that has no VM and does not have the package compiled in (`drv.check`, `drv.test`, `drv.install`). |
| `internal` | A bug or memory exhausted; also logged. |

The codes `nack`, `check`, `range`, `budget`, `trap` and `stopped` appear only inside node and driver error objects
(`err.code` of `node` events, `graph.status`, `drv.test`), never as a top-level `err.code`. `bus` and `timeout` appear
there too, and as a top-level `err.code` only from `spi.xfer`, `uart.xfer` and `drv.test` (rows above).
Code blocks (DRIVERS.md "Code") add `trap` (a crashed call) and `stopped` (three traps or exhausted budgets in a
row), and use `budget` for a call over its instruction or import-time budget.

## Commands

**C** = needs control (when another link holds it). `name?` is optional; defaults in parentheses. Results are the
content of `r`.

### Session and system

| `cmd` | C | Arguments | Result and notes |
|---|---|---|---|
| `hello` | | `control?` bool (false); `client?` text, ignored | `{proto: 1, fw, build, board, name, mac, caps, code?, cfg_formats: [1], drv_caps: 2, catalog_hash, limits, safe_mode, boot_note, control}`. `caps` is `["ble", "values"]`, with `"sim"` after `"ble"` in the simulator and `"code"` at the end when the firmware runs code blocks in its VM; `"values"`: the device has set values and a hardware profile (`values.*`, `hw.*`). `code` comes with `"code"`: `{abi: 1, budgets: {"drv_detect": [2000000, 150], "drv_init": [20000000, 2000], "drv_poll": [2000000, 150], "drv_write": [2000000, 150], "drv_stop": [500000, 100], "drv_safe": [500000, 100]}}`, instructions and import-time milliseconds per call. `catalog_hash` is 8 hex digits. `boot_note` is text or `null`. `control`: this link holds control now. |
| `ping` | | – | `{ms}` (device uptime). |
| `sys.get` | | – | `{name, protect: {current_a, peak_a, peak_ms, cells, cell_min_v, ntc_max_c}, power: {sleep_after_min}, ble: {mode}, chip: {model, mac, cpu_mhz}, flash_mb, psram_mb, reset_reason, fw, storage?: {total, used}}`; `cells` is a number or `"auto"`. |
| `sys.set` | C | Any subset of the settings, beside `cmd`: `name` (1–24 printable ASCII), `protect.current_a` 1–24 (the motor may stay above it for `peak_ms`), `protect.peak_a` 1–35 (above it the motor is cut at once; not below `current_a`), `protect.peak_ms` 0–2000, `protect.cells` `"auto"` or 3–7, `protect.cell_min_v` 2.5–3.7, `protect.ntc_max_c` 40–120, `power.sleep_after_min` 0–240 (0 = never), `ble.mode` `always` \| `button` \| `off` | `{name, protect, power, ble}` as in `sys.get`. Every field is checked before anything changes (`bad_args`). `storage` = applied but not stored. |
| `sys.reboot` | C | `mode?` `normal` \| `bootloader` \| `safe` (`normal`) | `{}`; reboots once the response has left (at most 500 ms later). |
| `sys.sleep` | C | – | `{}`; deep sleep after the response; TRIG, PLUS or MINUS wakes the device (a normal boot). |
| `sys.factory_reset` | C | `confirm` = `"erase"` | `{}`; erases all stored files (configurations, drivers, settings, kept and set values), then reboots; nothing pending is written back before the reboot. |
| `sys.log` | | `n?` 1–64 (20) | `{lines: [{ms, lvl, msg}], truncated?}`, oldest first, as many of the newest n as fit. `lvl` is `error`, `warn` or `info`. |

The `limits` object of `hello`: `line` 2048, `chunk` 1024, `xfer` 196608 (largest upload: a code module), `nodes` 64,
`links` 160, `driver_nodes` 8, `pixels` 256, `configs` 16, `config_bytes` 32768, `drivers` 48 (installed),
`driver_bytes` 16384, `overrides` 16, `in_flight` 4, `wasm_bytes` 196608 (one module), `code_packages` 4 and
`code_nodes` 6 (per configuration).

The device also goes to sleep by itself after `power.sleep_after_min` without motor, brush, button or link activity.

### Catalog and stored configurations

| `cmd` | C | Arguments | Result and notes |
|---|---|---|---|
| `catalog.get` | | – | `{x, size, crc, hash}`: download handle of the catalog JSON (an array of node type descriptors, up to 256 kB). |
| `cfg.list` | | – | `{active, items: [{id, name, note?, size, crc, builtin}], truncated?}`. `active` is `null` when none (safe mode). Notes are cut to 80 characters and left out entirely if the list would not fit otherwise. The built-in `default` is listed (`builtin: true`) unless a stored `default` replaces it. |
| `cfg.read` | | `id` | `{x, size, crc}`; `id` `default` without a stored file gives the built-in document. |
| `cfg.write` | C | `x` (staged document), `activate?` bool (false) | `{problems, g?, dropped?}`: validated and stored under the document's own `id`; with `activate` then run (`g`) and made active (stored first: if the start fails, the document stays stored but not active). `problems` holds the warnings. Hardware values move into the hardware profile once the document is stored (see [Settings](#settings-set-values-and-the-hardware-profile)); a refused document changes nothing. The configuration's set values are checked against the new document: `dropped` lists those that no longer fit; one equal to the stored value goes silently. A new `id` written with `activate` starts with the set values that ran ("save as"). `invalid_graph`, `storage` (store full or write failed). |
| `cfg.activate` | C | `id` | `{g, problems}`: runs a stored (or the built-in) configuration, makes it active, ends any preview. Every module starts anew: no state of a preview or of another configuration carries over. |
| `cfg.save` | C | `id?`, `name?` (1–40 characters) | `{id, g, dropped?}`: **Apply.** Stores the running graph under `id` (default: the active id), with `name` if given, makes it active and ends the preview. A new `id` is "save as"; the set values come along. Set values are kept as with `cfg.write` (`dropped`). If id or name changed, or values were dropped, the graph is reloaded so `graph.get` returns what was stored (new `g`). `bad_args` when there is no id (safe mode) and none is given. |
| `cfg.revert` | C | – | `{g, problems}`: discards the preview and runs the stored active configuration. `not_found` when none is active. |
| `cfg.rename` | C | `id`, `name?`, `new_id?` (at least one) | `{}`. `exists` if `new_id` is taken (`default` counts as taken), `refused` when `default` would get another id. The active pointer follows a renamed active configuration. |
| `cfg.delete` | C | `id` | `{}`. `refused` for `default` (it can be overwritten, not deleted), `in_use` for the active one. |

`crc` values are CRC-32 (IEEE 802.3, as zlib) as 8 lowercase hex digits; configuration ids match `[a-z0-9-]{1,32}`.
Every change posts a `cfg.changed` event. Renaming a configuration takes its set values along; deleting it deletes
them.

### Settings: set values and the hardware profile

Two layers of parameter values that are not in the configuration document (PLAN §4.7, proposal §5). A node's parameter
runs with: its **set value** (settable parameters only), else the document's value, else the **hardware profile**'s
(hardware parameters only), else the descriptor's default.

- **Set values** are what a person changed while using the vacuum. They belong to one stored configuration
  (`/cfg/<id>.values.json`, keyed `"<node>.<param>"`), take effect at once and never change the document; the file is
  written about 1 s after the last change, and at once before sleep, a restart, and switching, renaming or deleting
  the configuration. Only parameters the configuration pins in `settings` can have one, and only if they change live
  (no `rebuild`, no `hardware`, no `expr`); a set value runs only where the running graph pins its parameter. A preview
  runs with the set values of the active configuration; Apply keeps those that still fit (`dropped` in `cfg.write` /
  `cfg.save`).
- **The hardware profile** holds facts about the vacuum, the same for every configuration (`/sys/hardware.json`, keyed
  `"<type>.<param>"`): parameters with `"hardware": true` in the descriptor. A document that carries such a value
  overrides the profile for that configuration. When a configuration is stored or activated, its hardware values move
  into the profile if the profile has none for them, and values equal to the profile are removed from it; a differing
  value stays as its override.

| `cmd` | C | Arguments | Result and notes |
|---|---|---|---|
| `values.get` | | – | `{cfg, values}`: the configuration the set values belong to (`null` when none runs: safe mode, fallback) and its set values. |
| `values.set` | C | `values`: `{"<node>.<param>": value, …}` | `{values}` (all set values now). Every entry is checked against the running graph before anything changes (`bad_args` names the first that does not fit: no such module or parameter, not pinned, a hardware fact, needs a rebuild, out of range; in a preview also a setting the stored configuration does not pin: "… is a setting only in the unsaved changes: Apply first"). `refused` when no stored configuration runs; `busy` while a new graph starts; `storage` = applied, but the last write of the file failed (tried again). |
| `values.reset` | C | `keys?`: list of `"<node>.<param>"` (all) | `{values}`; the document's value runs again. Unknown keys are ignored. `busy` while a new graph starts. |
| `hw.get` | | – | `{params}`: the hardware profile, `{"<type>.<param>": value, …}`. |
| `hw.set` | C | `params`: `{"<type>.<param>": value or null, …}` | `{params, g?, problems}`: `null` removes an entry (the default applies again). The running configuration restarts with the new profile (`g`, `graph.changed` with `by: "hardware"`); if it does not start with it, nothing changes (`invalid_graph` with the problems). `bad_args` for a parameter that is no hardware fact or a value that does not fit. |

### Running graph

| `cmd` | C | Arguments | Result and notes |
|---|---|---|---|
| `graph.get` | | – | `{x, size, crc, g, preview}`: the newest graph (also one queued but not yet ticking) as a configuration document, with live parameter changes. `not_found` when no graph exists. |
| `graph.load` | C | `x`, `dry?` bool (false) | `{g, problems}`: validate, compile and hot swap; the running graph becomes a **preview**. On errors nothing changes (`invalid_graph`). With `dry` the document is only validated and the result is always `ok`: `{problems}` with errors and warnings. |
| `graph.param` | C | `node`, `param`, `value` | `{g}`: live parameter change. Non-structural parameters change in place (same `g`); structural ones (`rebuild`) recompile (new `g`). Makes the graph a preview. `not_found`, `invalid_graph` (problem `param` or `expr`), `busy` while a swap is pending. |
| `graph.status` | | – | `{g, nodes: [{id, state, err?: {seq, op, code, msg}, period_ms?, code?: {insns, host_ms, backend}, resources: [...]}], truncated?}`. `state`: `ok`, `init`, `missing`, `error`, `overrun`, `disarmed`. `period_ms` is the achieved poll period of I/O nodes. `code` (code blocks): the most instructions and import time (ms) one poll or write used over the last 10 s, and `backend` `"wasm"` \| `"native"`. |

A new generation runs from the next control tick (within 10 ms). Responses carry the generation it will have; a
`live.read` sent in the same instant may still see the previous one. Generations count from 1 at every boot.

### Live interaction

| `cmd` | C | Arguments | Result and notes |
|---|---|---|---|
| `sub.set` | | `ports?` `"*"` or list of `"node.port"` (`"*"`), `hz?` 0–50 (10), `sys_hz?` 0–10 (2), `leds?` bool (false), `disp?` bool (false) | `{g, map, truncated?}`; see [Telemetry](#telemetry). An unknown port gives `not_found` and leaves the link without a subscription. |
| `live.read` | | `ports?` as `sub.set` | `{g, v: {"node.port": value, …}, truncated?}`: one snapshot. |
| `input.button` | C | `btn` `trig` \| `plus` \| `minus`, `down` bool | `{}`. A virtual press lasts 1 s unless sent again; released when the session ends. |
| `override.set` | C | `port` `"node.port"` (output or input), `value` (`null` = invalid), `ttl_ms?` 1–5000 (1000) | `{}`. Forces the port until the TTL runs out; send again to keep it. `not_found`, `bad_args` (value does not fit the type), `busy` (16 overrides). |
| `override.clear` | C | `port?` (all) | `{cleared}`: false if there was nothing to clear. |
| `safety.arm` | C | `armed` bool | `{armed}`. Allows motor and brush while a preview runs. Cleared (event `safety` `armed`, telemetry `safety.armed`) when the preview ends, on STOP, on a latched protection fault, when the controlling session ends, and when a new preview adds a module that moves or commands; see [Preview](#preview). |
| `safety.stop` | | – | `{}`. Sets the stop latch (outputs off until `safety.reset`). Accepted from every link, with or without control. |
| `safety.reset` | C | – | `{state}`: clears the stop latch and latched faults (a cause still present raises them again). `state`: `ok`, `inhibited`, `stopped`, `fault`. |

Port values are numbers, `true` / `false`, colors as `"#RRGGBB"`, texts as strings, and `null` for invalid.

### I2C

| `cmd` | C | Arguments | Result and notes |
|---|---|---|---|
| `i2c.scan` | | `detect?` bool (false) | `{bus: {sda, scl}, mux, found: [{addr, mux_ch, used_by, matches}], truncated?}`. `mux` is `null` or `{addr, configured}`: the configuration's multiplexer, or without one a PCA9546 the scan found at 0x70–0x77 (it reads back channel masks written to it; addresses a running node owns are not tried); channels of either are scanned, and `configured: false` means a configuration that uses them must declare `i2c.mux`. `addr` like `"0x44"`; `mux_ch` `null` (main segment) or 0–3; `used_by` `null`, the id of the running node that owns the address, or `"system"` (INA237, multiplexer); `matches` the driver ids listing this address (empty for `system`). With `detect`, each candidate's `detect` sequence runs too (drivers without one stay listed); never on owned addresses. `sda`/`scl`: true = line high. |
| `i2c.xfer` | C | `addr` (number or `"0x44"`, 0x08–0x77), `mux_ch?` 0–3, `w?` hex bytes (`"00 E3"`, ≤ 64), `r?` 0–64 (0) | `{r, ms}`: write, repeated START, read; neither `w` nor `r` probes the address. `refused` for a write to 0x45 or to the multiplexer (reads are allowed), and while STOP or a protection fault is latched for any write other than a one-byte register pointer before a read ("Actuators are held (stopped): …"; not during an unarmed preview); `in_use` for an address a running node owns on this channel (a main-segment claim counts on every channel); `i2c` on bus failure. |
| `i2c.recover` | C | – | `{sda, scl}` after nine SCL clocks and a STOP. |

`mux_ch` needs a multiplexer in the running configuration (`i2c.mux`), otherwise `bad_args`. (During `i2c.scan` a
found multiplexer serves the detect sequences; it is opened per transaction and closed right after.)

### SPI and UART on J40

Raw access to a module on the J40 header before its driver exists (DRIVERS.md, "SPI and UART on J40"). Both refuse
with `in_use` what a running node owns: its chip select, IO2 (as chip select, D/C or RS-485 direction) or the UART.

| `cmd` | C | Arguments | Result and notes |
|---|---|---|---|
| `spi.xfer` | C | `cs?` `"io10"` (default) \| `"io2"`, `hz?` 100 000–20 000 000 (1 000 000), `mode?` 0–3 (0), `dc?` 0 \| 1, `w?` hex bytes (≤ 128), `r?` 0–128 (0), `duplex?` bool (false) | `{r, ms}`: one transaction with the chip select low: `w` goes out, then `r` bytes are read while zeros go out. With `duplex` `r` is what came in while `w` went out (as many bytes; `r` must be left out). `dc` drives IO2 as a display's D/C line during the transaction (`bad_args` with `cs` `"io2"`). While STOP or a protection fault is latched only a read without `w` is allowed, else `refused` ("Actuators are held (stopped): …"; not during an unarmed preview). `bus` or `timeout` on failure. |
| `uart.xfer` | C | `baud` 1200–1 000 000, `format?` (`"8N1"`), `rs485?` bool, `flush?` bool (true), `tx?` hex bytes (≤ 128), `rx?` 0–128 (0), `until?` one hex byte, `timeout_ms?` 1–2000 (100) | `{rx, got, timeout}`: opens the UART with these settings, drops bytes that came unasked (unless `flush` is false), sends `tx`, then receives `rx` bytes, or up to and with the byte `until` (at most 128 when `rx` is absent), within `timeout_ms`. A device that does not answer in time is a result: `timeout` true with what came. The port is closed afterwards, so the console gets its pads back (unless a running node holds it). While STOP or a protection fault is latched only a receive without `tx` is allowed, else `refused` ("Actuators are held (stopped): …"; not during an unarmed preview). `bus` if the port fails. The link waits for the answer: allow `timeout_ms` plus a second. |

### Drivers

| `cmd` | C | Arguments | Result and notes |
|---|---|---|---|
| `drv.list` | | `from?` 0–1000 (0) | An **array** `[{id, version, name, category, source: "bundled" \| "installed", in_use, code?, bytes?}]` starting at index `from`, as many as fit one line (about 1900 bytes). There is no `truncated` flag: ask again with `from` + the count received until an empty array comes back. Code packages carry `code` (`"wasm"` \| `"native"`: the back end that runs them) and, when installed, `bytes` (the module's size). |
| `drv.read` | | `id`, `part?` `"manifest"` \| `"wasm"` (`"manifest"`) | `{x, size, crc}` of the driver file (the installed copy, else the bundled one). `part: "wasm"`: `{x, size, crc, sha256}` of an installed package's module; `not_found` ("has no module on the device") for a declarative driver or a native package, `storage` if the module cannot be read, `bad_args` for another `part`. |
| `drv.check` | | `x`, `wasm?` | `{ok, problems: [{rule, severity, path, col?, msg}], tests: [{name, pass, msg}], code?, truncated?}`. Loads the file without registering it and runs its test vectors; the response is `ok: true` even for a bad file, `r.ok` says whether it passed. A code package needs its module as `wasm` (see below) and adds `code: {bytes, sha256, exports: ["drv_init", …], use: {"drv_init": {insns, host_ms}, …}}`, the most each function used across the vectors; a module that loads but cannot be instantiated is a problem at `/code` (`ok` false, no vectors run). A module that does not match `code.wasm_sha256` or that the VM refuses is the error `invalid_driver`, not a result. |
| `drv.test` | C | `x` or `id`, `wasm?` (with a code package's `x`), `addr` (I2C drivers), `mux_ch?`, `cs?` (SPI drivers without D/C: `"io10"` \| `"io2"`, the driver's default), `params?` object, `inputs?` object, `polls?` 1–20 (3), `trace?` bool (false) | `{detect, init, write?, polls, trace, code?, truncated?}`, see below. A failing device is a result, not an error. `refused` for 0x45 or the multiplexer, `in_use` if a running node owns the address or one of the driver's `aux` addresses (J40: the chip select, IO2 or the UART), `refused` for an actuator while actuators are held (STOP, a fault, an unarmed preview, the device menu), `not_found`, `invalid_driver` (also an actuator whose test vectors fail), `bad_args` (params or inputs), `unsupported`. |
| `drv.install` | C | `x`, `wasm?` (a code package's module), `force?` bool (false) | `{id, version, replaced, reloaded?}`. Stored in `/drv`; posts `catalog.changed`. If the running graph used the driver, it is recompiled with the new version (`graph.changed` with `by: "driver"`) and `reloaded` says whether that worked. An actuator is installed only if its test vectors pass, safe bytes included: else `invalid_driver` naming the failing test (path `/tests/k`). `exists` without `force` if the registered version is equal or newer; `storage` if 48 drivers are installed (packages included), if a code package does not fit (free space below module + manifest + 8 kB; the files it replaces count as free), or if the file could not be stored (the driver then runs until the next reboot). A code package's module is written first (`/drv/<id>.wasm`), then its manifest (`/drv/<id>.json`); its store is kept. |
| `drv.remove` | C | `id` | `{}`; a bundled version of the same id becomes active again; posts `catalog.changed`. A code package's module (`/drv/<id>.wasm`, removed last) and its store (`/kv/<id>.json`) go too. `refused` for bundled drivers, `in_use`. |

`drv.test` runs the driver from RAM against the real bus, blocking the link task for its duration (polls are spaced
by the driver's poll period, at most 500 ms). `detect` is `null` without a detect sequence, else `{ok, err?}`; `init`
is `{ok, err?}`; `write` (`{ok, err?}`) appears when init succeeded and the driver has a write sequence and is not a
display; `polls` (empty when init or write failed) is `[{ok, err?, ms, outputs: {port: value}}]`. Sequence errors
are objects `{seq, op, code, msg}`. `trace` (empty unless `trace` is true) lists every transaction as
`{phase, poll?, at?, w?, r?, ms, err?}`: `phase` is `detect`, `init`, `write`, `poll` or `safe`, `at` an aux address,
`err` a bus code. SPI entries add `dc` (0 or 1, with a D/C line) and give a full-duplex transaction as `x` (sent) and `r`
(received); UART entries are `tx`, `rx` (what came, possibly fewer bytes than asked: then `err` is `timeout`) or
`flush: true`. A J40 driver's UART is opened for the test and closed afterwards. The deinit sequence runs at the
end, untraced; an actuator then sends its safe bytes (traced, phase `safe`). The trace is cut to fit one line (`truncated`).

For a code package `drv.test` runs the functions instead of sequences, in the `drvvm` task while the link task waits
(the app allows 30 s): `drv_detect` if exported (else `detect` is `null`), `drv_init`, `drv_write` with `inputs` if
exported, the polls (spaced by `period_ms`, at most 500 ms), then `drv_stop`, untraced. An actuator then gets its
safe bytes and `drv_safe` (both traced, phase `safe`). A trap or an exhausted budget is a sequence error with code
`trap` or `budget` and ends the run (no more polls); when `drv_detect` ends it that way, `init` repeats that error,
since `drv_init` could not run. A hold that starts during the run (STOP, a fault, the link lost) ends the polls and
refuses the code's sends until the safe bytes. A logic block (`bus` `none`) needs no `addr` and its trace is
empty. Text outputs are strings. The result adds `code: {backend: "wasm" | "native", use: {"drv_init": {insns,
host_ms}, …}, log: [line, …], log_dropped}`: what each function used, and the block's log lines (at most 16; the
rest are counted in `log_dropped`). The run uses a scratch store that starts empty.

**Code packages** (DRIVERS.md "Code") travel as two uploads: the manifest as `x` and the module as `wasm`, a second
transfer handle. `wasm` is required with a code manifest given as `x` and refused with a declarative one (both
`bad_args`); with `id` the installed module is used. The module is checked against `code.wasm_sha256` and, when the
VM runs it, loaded once; `unsupported` when the firmware has no VM and the package is not compiled in. The last module
`drv.check`, `drv.test` or `drv.install` consumed stays in RAM, so `xfer.put` with its `sha256` can answer `have`
(see [Transfers](#transfers)). `graph.load` refuses more than 4 code packages or 6 code blocks in a configuration
(rule `limits`; code blocks also count towards the 8 driver nodes), and a native package used twice
(`<type> runs natively and can be used once`). At boot a `/drv/<id>.wasm` without its manifest is deleted; in safe
mode installed packages are not loaded, like installed drivers.

## Transfers

Documents larger than a line (configurations, drivers, code modules, the catalog, the running graph) travel through
two transfer slots. Uploads are staged with `xfer.put` / `xfer.data` and then named by handle `x` (a code module:
`wasm`) in a consuming command; downloads are offered by `catalog.get`, `cfg.read`, `graph.get` and `drv.read` and
read with `xfer.read`.

| `cmd` | Arguments | Result and notes |
|---|---|---|
| `xfer.put` | `size` 0–196608, `crc` (CRC-32, 1–8 hex digits), `sha256?` (64 lower-case hex digits) | `{x, chunk: 1024, have?}`. `busy` if both slots hold unfinished uploads. `have: true`: the device already holds these bytes and the slot is complete; skip `xfer.data` and pass `x` on. It answers so when `sha256`, `size` and `crc` match the last module consumed by `drv.check`, `drv.test` or `drv.install` (kept in RAM), or an installed `/drv/<id>.wasm`. |
| `xfer.data` | `x`, `o` (offset), `d` (Base64 of ≤ 1024 bytes) | `{o}` = bytes received. `o` must equal the bytes received so far (`bad_args`); `too_large` past `size`. |
| `xfer.read` | `x`, `o?` (0) | `{d, o, done}`: Base64 of up to 1024 bytes from `o`, the next offset, and whether the end was reached. Any order, repeatable. |
| `xfer.drop` | `x` | `{}`: frees the slot. |

- Handles are positive integers counted from 1 at every boot; `x` may be a number or a decimal string.
- The consuming commands `graph.load`, `cfg.write`, `drv.install`, `drv.check` and `drv.test` check that the upload
  is complete (`bad_args`) and matches its CRC (`crc`), and free the slot in either case. An upload larger than the
  command takes gives `too_large` and is freed as well.
- A code package's `wasm` handle is freed by `drv.check`, `drv.test` and `drv.install` in every case, also when the
  manifest is refused before the module is reached (it does not load, or `drv.install` finds 48 drivers installed).
- A slot expires **30 s after its last access**. When a slot is needed, finished downloads are evicted first, then the
  least recently used download; unfinished uploads are never evicted. A handle that existed but is gone gives
  `expired`, one never issued `not_found`.
- Uploads are limited to 196 608 bytes (a code module). Each consuming command keeps its own cap: configurations
  32 768 bytes (`graph.load`, `cfg.write`), driver files and package manifests 16 384, modules 196 608. Downloads are
  limited to 262 144 bytes.

## Telemetry

`sub.set` replaces the link's subscription. `ports` `"*"` (or absent) means every output of every node in graph
order, each node followed by its inputs marked `live` (the dashboard displays); a list may name outputs and inputs. The response returns the **map**, the ordered port keys that the `v`
arrays of `val` frames refer to; it is cut at 256 entries or about 1850 bytes (`truncated`). Rates: `hz` value
frames per second, capped at 50 on USB and 20 on Bluetooth (0 = none); `sys_hz` system frames (0 = none).

```jsonc
{ "t": "val", "g": 7, "ms": 123456, "v": [1840, 60, true, null, "#FF5A00", "23.5 °C"] }
{ "t": "val", "g": 7, "ms": 123556, "o": 41, "v": [12, 3] }   // continuation: v starts at map index 41
```

- A frame holds as many values as fit one line; the next frame continues where it stopped (`"o"` = offset into the
  map, present only when not 0) and the parts rotate, so a long map is refreshed at a lower rate.
- `g` is the graph generation. After a swap every subscribed link (including the one that caused it) receives
  `{"t":"evt","k":"sub.map","g":8,"map":[…]}` with the map re-resolved against the new graph (`"*"` = its outputs;
  listed ports that no longer exist are left out) before the first `val` frame of that generation.
- `live.read` gives the same values once, keyed by port: `{g, v: {"speed.value": 60}}`.

System frame (`sys_hz`, default 2 Hz):

```jsonc
{ "t": "sys", "ms": 123456, "cfg": "default", "preview": false, "safe_mode": false,
  "safety": { "state": "ok", "faults": [], "armed": false, "stopped": false }, "motor": "running",
  "rails": { "3v3": true, "5v": true, "mot": true, "brush": false },
  "bat": { "v": 24.1, "i": 3.2, "src": "bat", "soc": 72.5, "cells": 6 }, "temp": { "ntc": 31.0, "chip": 41.5, "ina": 33.0 },
  "tick_us": 310, "tick_max_us": 720, "i2c_err": 0 }
```

| Field | Content |
|---|---|
| `cfg` · `preview` · `safe_mode` | Active configuration id (`null` when none), whether the running graph is an unsaved preview, safe mode. |
| `safety` | `state` `ok` \| `inhibited` \| `stopped` \| `fault`; `faults` from `overcurrent`, `undervoltage`, `overtemp`, `overtemp_board`, `rail_3v3`, `rail_5v`, `power_fault`, `stall`, `no_current_sense`; `armed`; `stopped` (stop latch). |
| `motor` | `off`, `starting`, `running`, `stopping`, `fault`. |
| `rails` | 3V3_EXT, 5V_EXT, motor power (MOT_EN), brush output. |
| `bat` | INA237 voltage (V) and current (A), `null` when unavailable; `src` (`bat` or `usb`) only when valid. On battery also `soc`, the estimated charge in % (0–100, one decimal; `null` until the cell count is known), and `cells`, the cell count in use (`protect.cells`, else detected at rest; left out until known). The INA237 has no charge counter: `soc` comes from the resting voltage per cell on a Li-ion curve with `protect.cell_min_v` as 0 %, filtered over 5 s and held while more than 2 A flow and for 3 s after. It is the value the `battery` node's `percent` gives. |
| `temp` | NTC probe, chip and INA237 die temperature in °C, `null` when unavailable. |
| `tick_us` · `tick_max_us` | Duration of the last graph tick; longest tick of the current or previous one-second window. |
| `i2c_err` | Failed Qwiic bus transactions since boot. |

Mirrors (requested with `leds` / `disp`; at most every 100 ms and only when changed; sent with `sys` priority):
`{"t":"led","px":"FF5A00FF5A00…"}` with six uppercase hex digits (RRGGBB) per pixel of the LED output, and
`{"t":"disp","node":"oled","ui":{…}}` for each display driver node (up to four): what it shows, which the app draws
with the device's own screens code (compiled to WebAssembly), so the mirror shows the device's pixels. `ui` is
`{"on":true,"scale":1,"mode":"screen","screen":{"type":"big","slots":["1840"],"bar":null,"labels":"Speed"}}` for a
screen (`type` as the parameter `screen<n>`; `slots` the texts the type uses; `bar` in % or `null`; `labels`,
`icon`, `decimals` and, for `trend`, `trend` with the last 64 samples when they apply),
`{"on":true,"mode":"menu","menu":{"cursor":0,"editing":false,"rows":[["Speed","2"],["Info",""]]}}` while the device
menu is on it (a window of up to eight rows around the cursor), or `{"on":true,"mode":"note","note":"…"}` for a short
note. Earlier firmware sent `"lines"` and `"bar"` instead. Pixel displays (the native `is31fl3741` matrix) send
`{"t":"disp","node":"matrix","w":13,"px":"000000FF5A00…"}` instead: the row width and RRGGBB per pixel, row by row,
upright and before brightness and the current limiter.

## Events

Events go to every link with a session; events that occur while no session exists are dropped. Clients ignore kinds
they do not know.

| `k` | Fields | Sent when |
|---|---|---|
| `node` | `node`, `state`, `err?: {seq, op, code, msg}` | A node changes state (`ok`, `init`, `missing`, `error`, `overrun`, `disarmed`). `err` is the last error while the state is not `ok`. |
| `safety` | `what`, `fault?`, `on` | `what`: `fault` / `cleared` (with `fault`), `stop`, `reset`, `inhibit` (`on` = outputs inhibited now), `armed` (`on` = armed). |
| `motor` | `state` | The motor changes state. |
| `button` | `btn`, `down`, `virtual` | A debounced press or release (`trig`, `plus`, `minus`, `boot`), physical or virtual. |
| `graph.changed` | `g`, `by` | A new generation started. `by`: `load`, `param`, `activate`, `revert`, `save`, `rename`, `driver`, `hardware`, `boot`. Not sent to the link whose `graph.load` or `graph.param` caused it (its response carried `g`); for every other cause all links get it. If two changes are queued before the first is announced, the first is reported with `by: "load"` to all links. |
| `sub.map` | `g`, `map` | See [Telemetry](#telemetry); only to subscribed links. |
| `cfg.changed` | `what`, `id?`, `reverted?: true` | `what`: `list` (stored set changed), `active` (active configuration changed), `reverted` (a preview was dropped after the app was gone), `values` (the set values of configuration `id` changed), `hardware` (the hardware profile changed; no `id`). |
| `catalog.changed` | `hash` | A driver was installed or removed. |
| `session` | `what: "control_lost"` \| `"expired"` | `control_lost`: only to the link that lost control to another `hello`. `expired`: to a link whose session had ended by silence, at its next request other than `hello` (see [Sessions and control](#sessions-and-control)). |
| `log` | `lvl`, `msg` | Every log line of level `error`, `warn` or `info`. |
| `warning` | `what`, `value` | Reserved; not sent by the current firmware. |

## Preview

`graph.load` and `graph.param` make the running graph a **preview**: it is not the stored active configuration
(`sys.preview`, `graph.get.preview`). While a preview runs, motor and brush stay off (their nodes report `disarmed`,
safety state `inhibited`) until `safety.arm {"armed": true}`. Actuator drivers are held the same way: their safe bytes
go out once, they only read, and they report `disarmed` (also on STOP, a fault, in the device menu and, without a
controlling app, until the preview reverts). A preview ends with `cfg.save` (it is stored and becomes
active), `cfg.revert`, `cfg.activate` or `cfg.write` with `activate`; arming ends with it.

The arm also ends, with the `armed` event (`on: false`), on STOP and on a latched protection fault (after `safety.reset`
the user arms again), at once when the controlling session ends (even while other sessions stay; until a `hello` with
`control: true` arrives, actuators are held and `safety.arm` answers `armed: false`), and when a `graph.load` adds a
module that moves or commands (motor, brush, a driver with `actuator`, a driver that `commands` and is no display) that
the running graph did not have under the same id and type. After the inhibit ends (arming, Apply), motor and brush start
only once their run request was off: a trigger held, or a toggle left on, has to be released first. Apply carries the
state of the preview's modules into the stored configuration; a revert starts it anew.

If the controlling session ends, or the last session ends, the preview reverts **10 s** later to the stored active
configuration (`cfg.changed` with `what: "reverted"`, `graph.changed` with `by: "revert"`), unless a `hello` with
`control: true` arrives first. If that configuration no longer starts, the fallback of the next section runs.

## Boot and safe mode

At boot the device runs, in this order of fallback:

1. the stored active configuration (`/cfg/active`; `default` when none is stored or the id is invalid);
2. the built-in default (`configs/default.json` in the firmware image), with a `boot_note` naming the configuration
   that did not start and its first problem; the stored active pointer is left unchanged;
3. an empty graph (`cfg` `null`), with a `boot_note` that also says why the default did not load.

**Safe mode** is entered when the boot counter reaches 3 (three boots without 20 s of uptime in between) or when PLUS
and MINUS are held at power-on; `sys.reboot {"mode": "safe"}` sets the counter so the next boot enters it. In safe mode
the graph is empty, installed drivers are not loaded (bundled ones are), `hello.safe_mode` and `sys.safe_mode` are true,
`cfg.list.active` is `null`, and `boot_note` says why, e.g. "Safe mode (the device restarted repeatedly): no stored
configuration or installed driver was loaded". Stored configurations can still be read, written and activated. The
counter is cleared after 20 s of running; the next boot after that is normal.

## I2C devices and hot plug

- A driver node that fails three polls, writes or probes in a row reports `missing` (bus codes `nack`, `bus`,
  `timeout`; other codes give `error`, retried every 5 s) and retries its init every second, so a replugged device is
  initialised again by itself.
- A running node that has not talked to its device for **500 ms** is probed (address only, no data), so an unplugged
  display or a slowly polled sensor is noticed too.
- After a failure that may mean "unplugged" (`nack`, `bus`, `timeout`) polls and writes pause and the probe repeats at
  the poll period, at most every 500 ms. When the device answers again, init runs before any poll: a replugged device
  comes back powered up and uninitialised.
- Errors from a probe have `seq: "probe"` and a message like `no answer from 0x44` (or `bus error at 0x44`).
- With a PCA9546 configured (`i2c.mux`), every transaction first writes the channel register (the main segment = all
  channels off), so a replugged multiplexer never keeps a stale selection.
- A transaction that fails with a bus error or timeout while SDA or SCL reads low triggers a bus recovery (nine SCL
  clocks and a STOP), at most once per second, logged as the warning "I2C bus was held low; recovered with nine
  clocks".
- When 3V3_EXT comes back after being off, the bus is recovered and every I/O node runs its init again.

## Simulator

`hello.caps` contains `"sim"` in the simulator, which adds these commands (no control needed):

| `cmd` | Arguments | Result and notes |
|---|---|---|
| `sim.get` | – | `{battery_v, ntc_c, motor: {tacho, inertia_s, rpm}, fault, devices: [{driver, addr, mux_ch?} \| {driver, bus: "spi", cs} \| {driver, bus: "uart"}], speed}`; `ntc_c` and `fault` may be `null`. |
| `sim.set` | `battery_v?` 0–36, `ntc_c?` −40…150 or `null` (open probe), `motor?: {tacho?, inertia_s?}` (0.01–10, clamped), `fault?` `overcurrent` \| `rail_3v3` \| `rail_5v` \| `null` | As `sim.get`. |
| `sim.time` | `speed` 0–100 | `{speed}`: time factor of real-time runners (1 = real time, 0 = paused). |
| `sim.device.add` | `driver`, `addr` (I2C drivers), `mux_ch?` 0–3, `cs?` (SPI drivers: the driver's chip select by default) | `{}`: a fake device that answers from the driver's first test vector (and its `aux` addresses); `driver` `"is31fl3741"` (a native type, no driver file) plugs a register model of the RGB matrix chip instead. The first device behind a channel plugs a simulated PCA9546 in at 0x70; it goes with the last one. A J40 driver's device sits on its chip select or on the UART instead of an address. `exists` if a device sits there, `busy` (8 devices), `not_found` (no driver or no test vector). |
| `sim.device.remove` | `addr` and `mux_ch?`, or `cs` (a J40 SPI device), or `uart: true` | `{}`; `not_found`. |
| `sim.inject` | `port`, `value` (`null` or absent clears) | `{}`: forces a port, kept as an override refreshed every 500 ms until cleared; at most 8 ports. |

`caznic-tool run [--tcp <port>] [--fs <dir>] [--fast]` runs the simulated device as a process (build it with
`sim/run-tests.sh --build`; the binary is `sim/out/host/caznic-tool`). By default it reads requests on stdin and
writes lines to stdout; log lines go to stderr. `--tcp` listens on 127.0.0.1 and serves one client at a time; a
disconnect ends that session and the next client may connect. `--fs` is the directory that holds the device files
(default `caznic-fs` in the working directory). Virtual time follows the wall clock times the `sim.time` factor;
with `--fast` it runs as fast as possible, one input line per 5 ms slot, and the process exits 500 ms (virtual) after
stdin ends, which suits scripted sessions such as `sim/tests/sessions/basic.jsonl`:

```text
> {"req":1,"cmd":"hello","control":true}
< {"req":1,"ok":true,"r":{"proto":1,"fw":"0.1.0","build":"host",…,"caps":["ble","sim","values"],…,"safe_mode":false,"boot_note":null,"control":true}}
> {"req":2,"cmd":"xfer.put","size":188,"crc":"87ac6744"}
< {"req":2,"ok":true,"r":{"x":1,"chunk":1024}}
> {"req":3,"cmd":"xfer.data","x":1,"o":0,"d":"eyJjYXpuaWMiOjEsImlkIjoic2NyaXB0Iiwi…"}
< {"req":3,"ok":true,"r":{"o":188}}
> {"req":4,"cmd":"cfg.write","x":1,"activate":true}
< {"req":4,"ok":true,"r":{"g":2,"problems":[{"rule":"no_motor","severity":"warning","msg":"No motor module: the vacuum will not run"},…]}}
> {"req":5,"cmd":"sub.set","ports":["m.out"],"hz":10,"sys_hz":1}
< {"req":5,"ok":true,"r":{"g":2,"map":["m.out"]}}
```

The staged document is a two-node configuration (`const_num` 21 into `math` multiply by 2); events such as
`graph.changed` arrive between the responses, and value frames `{"t":"val","g":2,"ms":40,"v":[42]}` follow.

## Versioning

- `proto` is an integer. Additive changes (new commands, new optional arguments, new result fields, new events or
  frame fields) do not bump it; clients ignore unknown fields and event kinds. A breaking change bumps it. The app
  supports the current and the previous `proto`.
- `cfg_formats` lists the configuration format versions the firmware reads (`[1]`); `drv_caps` is the driver
  interpreter level, 2 (a driver's `requires` must not exceed it; an actuator requires 2).
- `fw` is a semantic version; `catalog_hash` (CRC-32 of the catalog JSON) changes whenever a node type is added,
  replaced or removed, so apps can cache the catalog per hash.

## Porting

The core (`firmware/components/core`) is portable C. A platform implements `hal/hal.h`, describes itself in a
`core_platform_t`, calls `coreInit` once and then calls the step functions periodically. References: the ESP32-S3
port (`firmware/components/port_esp32/*.c`, `firmware/main/`) and the single-threaded host port (`sim/port_host/`,
used by the tests, `caznic-tool` and the WebAssembly simulator).

### The HAL

Every function of `hal/hal.h` must exist. Board bring-up before `coreInit` (outputs low, mounting the file system) is
the port's own business.

| Group | Function | Expected semantics |
|---|---|---|
| Time | `halNowMs`, `halNowUs` | Monotonic time since boot. |
| | `halDelayMs` | Blocks the calling task (driver waits in the io task, `drv.test` in the link task, code blocks' `cz_delay_us` in the `drvvm` task, 5 ms rail settle at boot). Must not return early: the ESP32 port tops up the last tick with a busy wait. |
| | `halDelayUs` | Short busy wait. |
| Sync | `halMutexCreate`, `halMutexLock`, `halMutexUnlock` | Blocking mutex (the graph lock, the I2C bus lock). The ESP32 port uses recursive mutexes. |
| | `halCriticalEnter`, `halCriticalExit` | Very short sections shared between tasks (never with ISRs doing I/O); the ESP32 port uses one spinlock. |
| Memory | `halMemAlloc`, `halMemFree` | `HAL_MEM_FAST` internal RAM, `HAL_MEM_BIG` PSRAM; may fall back; NULL on failure. Called at boot and from the link and `drvvm` tasks only (the VM takes its modules and instances from PSRAM, at most 4 MiB). |
| Rails | `halRailSet`, `halRailGet` | 3V3_EXT and 5V_EXT load switches. |
| Outputs | `halMotorEnable`, `halBrushEnable` | MOT_EN and BRUSH_EN. |
| | `halOutputsKill` | Both low immediately; ISR-safe. |
| Fault line | `halFaultLineLow` | True while PWR_FLT_N is asserted. |
| | `halFaultSetHandler` | Handler called from the ISR after `halOutputsKill`. |
| Motor signal | `halMotorSigMode`, `halMotorPwm` | Off, PWM (frequency, duty 0–1, not inverted) or UART on J61. |
| | `halMotorUartConfig`, `halMotorUartWrite`, `halMotorUartRead` | Baud and parity `N`/`E`/`O` (RX inverted inside); write and read return the bytes moved and are called from the control task, so they must return at once. |
| | `halTachoCount` | Monotonic tacho pulse count. |
| Buttons | `halButtonRaw` | True while pressed, raw level (the core debounces). |
| LEDs | `halStatLed`, `halLedsWrite` | Status LED; LED strip with `count` pixels of GRB bytes. |
| Analog | `halNtcMillivolts`, `halChipTempC` | False when the reading failed. |
| I2C | `halI2cXfer` | One transaction: write, repeated START, read; no data = address probe. Returns `ERR_OK`, `ERR_NACK`, `ERR_BUS` or `ERR_TIMEOUT`, and must time out rather than hang. Called only under the core's bus lock. |
| | `halI2cSetSpeed`, `halI2cRecover`, `halI2cLineLevels` | Clock in Hz; nine clocks + STOP; line levels (true = high). |
| SPI (J40) | `halSpiXfer` | One transaction with the chip select (IO10 or IO2) low and IO2 as D/C when asked: any length (the port splits it for DMA, CS stays low), zeros out when there is no send buffer. `ERR_OK`, `ERR_BUS` or `ERR_TIMEOUT`. Called only under the core's SPI lock. |
| | `halSpiXferEx` | As `halSpiXfer`; with `keepCs` the chip select stays low after the transfer until the next transfer without it, or `halSpiRelease` (code blocks, `CZ_SPI_KEEP_CS`). |
| | `halSpiRelease` | Frees the bus; its pins float again, MISO pulled up (an empty bus reads FF), and IO2 if SPI drove it, never while it is the direction line of an open RS-485 UART (the core calls it when no running node uses SPI). |
| UART (J40) | `halUartOpen`, `halUartClose` | Opening routes the TXD0 / RXD0 pads from the debug console to this UART (baud, data bits, parity, stop bits, RS-485 direction on IO2, high while sending); closing gives them back. Open again = reconfigure, without giving the pads back in between. |
| | `halUartWrite`, `halUartRead`, `halUartFlushRx` | Write returns once the bytes are out (bounded wait); read never blocks; flush drops what came. |
| Files | `halFsRead` | `ERR_NOT_FOUND`; `ERR_TOO_LARGE` if the file is longer than the buffer. |
| | `halFsWrite` | Atomic (temp file + rename). Paths: `/cfg/<id>.json`, `/cfg/active`, `/drv/<id>.json`, `/drv/<id>.wasm` (a code package's module), `/kv/<id>.json` (a code package's store), `/sys/settings.json`. |
| | `halFsRemove`, `halFsList`, `halFsFree`, `halFsFormat` | Remove; list file names (without directory) with sizes; total and used bytes; erase everything. |
| Link | `halLinkWrite` | Returns the bytes accepted; **never blocks** (the core sends the rest later). |
| | `halLinkConnected` | USB: a host is attached; Bluetooth: connected with TX notifications on. |
| System | `halReset` | Does not return. `HAL_RESET_SAFE` must make the next boot enter safe mode (set the boot counter to 3); `HAL_RESET_BOOTLOADER` enters the ROM download mode. |
| | `halSleep`, `halWakeCause` | Deep sleep with wake on TRIG, PLUS, MINUS; the wake cause and button after boot. |
| | `halChipInfo` | Model, MAC `"AA:BB:CC:DD:EE:FF"`, reset reason, flash and PSRAM size, CPU MHz. |
| | `halBootCounterGet`, `halBootCounterSet` | Survives resets (RTC memory), 0 after power-on. |
| | `halLog` | One log line (ESP32: the ESP-IDF console on UART0, never the USB link). |

### Platform description and boot

`core_platform_t` (`include/caznic/core.h`): `drivers` / `driverCount` (bundled driver files as `core_file_t`
`{name, text, len}`), `defaultConfig` (the built-in default configuration; may be NULL, then the device boots an
empty graph with a boot note), `fwVersion`, `build`, `board` (reported by `hello`), `sim` (adds `"sim"` to `caps`;
the platform registers its own commands with `protoAddCommands` after `coreInit`) and `vmTask` (true when a `drvvm`
task calls `drvvmStep`; otherwise code-block jobs run inline where they are posted, as on the host).

`coreInit` runs the boot sequence: boot-loop guard and safe mode, services (3V3_EXT on), settings, catalog (native
nodes, bundled drivers, installed drivers unless in safe mode), link layer, configuration with its fallbacks, then it
lifts the boot inhibit of the power outputs. It always returns `ERR_OK`; problems end up in the log and the boot note.
`coreShutdown` frees everything (host only).

### Step functions

| Function | Period | ESP32 task (priority, core) | Work |
|---|---|---|---|
| `safetyStep` | 10 ms | `safety` (22, core 1) | Fault bookkeeping, supervised limits, stop latch. |
| `controlStep` | 10 ms | `control` (20, core 1) | Feeds the watchdog, buttons, graph tick, motor, brush, status LED. |
| `ioStep` | 5 ms | `io` (10, core 1) | Bus power check, battery, NTC and chip temperature, driver I/O, LED strip. |
| `linkStep` | 5 ms | `link` (8, core 0) | Requests, preview revert, telemetry and events, transfer expiry, freeing replaced graphs, flushing output, reboot / sleep / boot-counter housekeeping, writing code-package stores. |
| `drvvmStep` | 2 ms | `drvvm` (10, core 1, stack 24 kB), only with `vmTask` | Code blocks: runs every queued VM job (start, poll, write, safe, stop of code nodes; `drv.check` and `drv.test` runs). |
| `safetyWatchdog` | 100 ms | `esp_timer` callback | Cuts the outputs if `controlStep` was silent for 300 ms; resets after 2 s. |

On the device each step runs in its own FreeRTOS task at a fixed rate (`xTaskDelayUntil`; a step that overran is
followed by the next without a pause). Received bytes are pushed with `linkRxBytes(link, buf, n)` from any task: the
USB reader task (priority 9, core 0) and the NimBLE host task. The host runs everything in one thread on a virtual
clock, per 5 ms slot: plant model, `safetyStep` and `controlStep` (every second slot), `ioStep`, `linkStep`, the
simulator commands, `safetyWatchdog` (every 20th slot), then a requested reset.

### Threading rules

- Each step function is always called from the same single task; different steps and `safetyWatchdog` may run
  concurrently. On a single-threaded platform mutexes and critical sections may be no-ops (as in `hal_host.c`).
- Shared state is protected inside the core: the graph lock between the control tick, the io task and link-side
  readers and changes; the bus lock around every I2C transaction (io task, sense task, the `drvvm` task for code
  blocks, and the link task for `i2c.*` and `drv.test`); critical sections for the event queue, the log ring, the
  receive rings, virtual buttons and the graph hand-over to the io task.
- Must never block: `halLinkWrite`, and everything `safetyStep` and `controlStep` call (outputs, rails, motor signal
  and UART, buttons, status LED). The tick never allocates and never touches the bus. `halI2cXfer` and file
  functions may take milliseconds; they run in the io, `drvvm` and link tasks, which have the lowest priorities.
- `linkRxBytes` copies the bytes (4 kB ring per link); a full ring drops the excess.
- Code blocks run only inside jobs: the io task posts start, poll, write, safe and stop jobs and picks up the result
  in a later step; the link task posts `drv.check` and `drv.test` runs and waits for them. On the device the `drvvm`
  task runs the jobs one after another. It shares the io task's priority and core and relies on FreeRTOS time
  slicing, so a long VM call cannot starve the io task (the ESP32 build fails without `configUSE_TIME_SLICING`). On
  the host jobs run inline.

### A first `hello`

1. Implement every HAL function; stubs are enough at first (rails, motor, LEDs and analog may do nothing,
   `halI2cXfer` may return `ERR_NACK`, file functions `ERR_NOT_FOUND` and an empty list), but `halNowMs` must advance
   and `halMemAlloc` must succeed (the link buffers take about 52 kB). `halFaultLineLow` should return false, or the
   safety layer reports a power fault.
2. Call `coreInit` with a `core_platform_t` (no drivers and no default configuration are fine).
3. Call `linkStep` every 5 ms, with `halLinkConnected(LINK_USB)` true and `halLinkWrite` passing bytes to the host.
4. Feed received bytes with `linkRxBytes(LINK_USB, …)` and send `{"req":1,"cmd":"hello"}` followed by a newline.

The graph starts running once `controlStep` is called as well; `ioStep` and `safetyStep` add I/O and protection.
