# AI access (MCP)

The caznic connect desktop app runs a [Model Context Protocol](https://modelcontextprotocol.io) server, so an AI client
(Claude Desktop, Claude Code, Codex, Gemini CLI, Cursor, VS Code, LM Studio, …) can do everything the app can do: connect a
device, read live values, edit the node graph, write and test drivers for Qwiic and J40 modules, flash firmware. Every call goes through
the same App API commands as a click, appears in the app's activity feed, and the STOP button always wins.

The web app (caznic.xyz) has no MCP server: a web page cannot open a local port.

## Address

```
http://127.0.0.1:47821/mcp
```

Streamable HTTP, local only. If 47821 is taken, the app uses the next free port (up to 47840) and shows the actual
address on the Connect screen and in Settings › App under **AI access**, with a row per client.

## Client setup

Every client gets the same entry, named `caznicos`: this app's binary with the argument `mcp-stdio`, a small
stdio ↔ HTTP proxy built into the app. It finds the running app's server on whatever port it got and starts the app
when it is closed, also when the app quits or restarts while the client stays connected: the next call finds the app
again, gets a new session and is sent once more. So no address, port or secret goes into any client's settings or any
link. A debug build registers as `caznicos-dev`, so it never replaces the installed app's entry.

**Connect** uses each client's own official way to add a server:

| Client | Connect | Checked |
|---|---|---|
| Claude Desktop | Writes a Claude extension (`CaznicOS.mcpb`, manifest 0.3, server type `binary` starting the app's binary) and opens it with Claude, which shows its own install dialog. Its version is above any installed one of the same name, or Claude would only show the installed one. | Same shape as a working installed extension, 2026-12-04 |
| Claude Code | `claude mcp remove --scope user caznicos` (only for an entry it has), then `claude mcp add --scope user caznicos -- <app> mcp-stdio` | Run against Claude Code 2.1.334 in an isolated home, 2026-12-04 |
| Codex | `codex mcp remove caznicos`, then `codex mcp add caznicos -- <app> mcp-stdio` | Run against the Codex inside ChatGPT, isolated, 2026-12-04 |
| Gemini CLI | `gemini mcp remove --scope user caznicos`, then `gemini mcp add --scope user caznicos <app> mcp-stdio` | From its documentation (not installed here) |
| Cursor | `cursor://anysphere.cursor-deeplink/mcp/install?name=caznicos&config=<base64 of {"command","args"}>` | Cursor's install links |
| VS Code | `vscode:mcp/install?<{"name","type":"stdio","command","args"}>` | VS Code's install links |
| LM Studio | `lmstudio://add_mcp?name=caznicos&config=<base64 of {"command","args"}>` | lmstudio.ai/docs/app/mcp/deeplink |

Goose (its install links only start npx, uvx, jbang, goosed or docker), Windsurf and OpenCode have no way to add a
local program from outside; their rows offer the config snippet to copy. Every row also has Copy: for the
command-line clients the same command Connect runs, to paste into a terminal when the app cannot find the tool.

The app looks for the command-line tools the way a terminal would (the login shell's PATH), then in the usual install
folders (`~/.local/bin`, nvm, fnm, Homebrew …), then in the copies inside apps: Codex inside ChatGPT, Claude Code
inside Claude Desktop.

Each row says what the client already has under the name, read from its own settings file: **Connected** (this app),
**Needs update** (another copy of caznic connect, for example after the app moved, or the HTTP address an earlier version
wrote) or **Name in use** (something else). Connect replaces a command-line client's entry of another program only
after asking. The app refuses to connect while it runs from the disk image or a quarantine copy (App Translocation):
every client would start a binary that goes away.

Earlier versions wrote `caznicos` straight into Claude Desktop's `claude_desktop_config.json`. Once Claude has the
extension, the app removes that entry (only if it starts CaznicOS) and keeps a backup next to the file. Only the entry
is cut out of the text, the rest of the file stays as it was, and the file is replaced in one step (a new file renamed
over it), at most once per app start.

The routes live in `shells/desktop/src-tauri/src/mcp/`: `install.rs` (rows, links, commands, with the date they were
last checked), `claude.rs` (the extension), `cli.rs` (finding and running the tools), `entries.rs` (what each client
has).

## Tools

The tool list is generated at runtime from the App API registry (`app/src/api/commands/*`): every command that is not
UI plumbing becomes a tool, its name with dots replaced by underscores (`graph.connect` → `graph_connect`), its input
schema converted from the command's zod schema. The list therefore cannot drift from what the app can do. PLAN §8.4
has the full table; `tools/list` is the authoritative one.

Results are returned as `structuredContent` plus the same JSON as text. Failures set `isError` and carry
`{code, message, hint}` with the same stable codes the app uses (PLAN §6.4).

The server instructions tell a model how to work: read `device_status` and `graph_get` first, edit with small graph
commands, check problems after each edit, verify with live values, and ask before `configs_save` unless the user asked
for the change to be kept.

**Code packages** (custom blocks in C, DRIVERS.md "Code") use these tools; `drivers_guide {section: "code"}` is the
guide to read first:

- `drivers_build {files}` or `{id}` compiles the package's `driver.json` and `src/*.c` / `src/*.h` to WebAssembly in
  the desktop app and keeps it in the app's library as a bundle. It returns `{ok, id, bytes, sha256, diagnostics, ms}`
  (on failure `{ok: false, id, diagnostics, ms, log}`), never the module. Where the app cannot build (the web app's
  API), it fails with `unsupported`: "Building needs the desktop app or `caznic-tool driver build`".
- `drivers_validate`, `drivers_test` and `drivers_install` take `json` (a driver file), `bundle` (the text of a
  `.czpkg`) or `id` (a library entry, such as the build just made). Validating a code package needs a connected device
  or the simulator.
- `drivers_get` returns a code package's manifest with `code: {sha256, bytes, backend?, sources}`: the sources only when
  this computer's library holds exactly the build the device runs, else `sources: null` and a note.
- `drivers_list` marks code packages (`code` `"wasm"` or `"native"`).

Opening and exporting `.czpkg` files are buttons in the Drivers panel, not tools.

## What the user sees

- A header chip shows that an AI is connected and pulses on activity.
- Every call is listed in the activity feed: the command's title, a one-line summary and, if it failed, the error (a
  no to a question shows as cancelled).
- With **Follow AI** on (the default) the app switches to the tab a call affects.
- `firmware_flash` and other destructive actions ask the user in the app before they run.
- So do actions that let something move or talk to a module (proposal §2.5): `device_arm_outputs` when the
  configuration has actuators beyond the motor and brush or J40 modules that send commands ("Arming lets the motor,
  the brush and the relays move."), `drivers_install` for an actuator or a J40 driver that sends bytes ("It sends
  commands to the module on J40 …", never "sandboxed"), `drivers_test` of an actuator, and the first module on the
  J40 UART (once; an actuator there adds the boot-text warning, also once). A no ends the call with `cancelled`.
- `drivers_install` of a code package always asks, and the dialog says what the code can reach:
  - a logic block: "Demo counter runs its own code. It only reads its inputs and sets its outputs, within a fixed
    memory and time limit per step.";
  - with a bus: "Demo servo runs its own code and can command the module at I2C address 0x40, 0x41, … or 0x47 on
    Qwiic: it decides itself what it sends there." (on J40: "… can command the module on J40 (SPI): …");
  - an actuator adds, before that, what it moves and how the device holds it, and after it "If its code fails or runs
    too long, the device stops its traffic and sends the safe bytes."

  `drivers_test` of a code package asks only when it is an actuator ("Test the actuator on the device?"), and
  `drivers_build` and `drivers_validate` never ask: they change nothing on the device.

## Security

- The server binds to `127.0.0.1` only.
- DNS-rebinding protection: requests whose `Host` is not a loopback name are refused, and so is any request that
  carries an `Origin` header (a web page). MCP clients do not send one.
- There is no authentication: any program running as the user on this computer can connect, the same as with a USB
  serial monitor. An optional bearer token is planned (PLAN Q7).

## How it works

```
MCP client ──HTTP──▶ rmcp server (Rust) ──"mcp:call" event──▶ webview: api.execute(tool, args, 'ai')
                          ▲                                            │
                          └───────────── mcp_result(call_id, …) ◀──────┘
```

`shells/desktop/src-tauri/src/mcp/` holds the server (`server.rs`), the bridge with timeouts (`bridge.rs`, 30 s per
call, 180 s for flashing and for `drivers_build`, `drivers_test` and `drivers_install`), client setup (`install.rs`)
and the stdio proxy (`stdio.rs`);
`shells/desktop/src/mcp-host.ts` is the webview half. When a call times out, the bridge sends "mcp:cancel" with its id
and the webview drops that call if it still waits in the command queue, or withdraws the confirmation it is waiting
for, so the action cannot run later. Other calls and the user's own questions are not touched.
