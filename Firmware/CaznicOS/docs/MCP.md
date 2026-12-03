# AI access (MCP)

The CaznicOS desktop app runs a [Model Context Protocol](https://modelcontextprotocol.io) server, so an AI client
(Claude Code, Claude Desktop, Cursor, VS Code, Codex, OpenCode, …) can do everything the app can do: connect a
device, read live values, edit the node graph, write and test I2C drivers, flash firmware. Every call goes through
the same App API commands as a click, appears in the app's activity feed, and the STOP button always wins.

The web app (caznic.xyz) has no MCP server: a web page cannot open a local port.

## Address

```
http://127.0.0.1:47821/mcp
```

Streamable HTTP, local only. If 47821 is taken, the app uses the next free port (up to 47840) and shows the actual
address on the Connect screen under **AI access**, with Copy and Install buttons per client.

## Client setup

| Client | Setup | One click |
|---|---|---|
| Claude Code | `claude mcp add --transport http caznicos http://127.0.0.1:47821/mcp` | Copy |
| Claude Desktop | Adds `{"command": "<CaznicOS binary>", "args": ["mcp-stdio"]}` as `caznicos` to `claude_desktop_config.json` (a backup is kept); restart Claude Desktop | Install |
| Cursor | Deep link `cursor://anysphere.cursor-deeplink/mcp/install?name=caznicos&config=<base64 of {"url": …}>` | Install |
| VS Code | `code --add-mcp '{"name":"caznicos","type":"http","url":"http://127.0.0.1:47821/mcp"}'` | Copy |
| Codex | `codex mcp add caznicos --url http://127.0.0.1:47821/mcp` | Copy |
| OpenCode | `opencode mcp add caznicos --url http://127.0.0.1:47821/mcp` | Copy |

Claude Desktop only launches local commands, and its custom connectors are reached from Anthropic's servers, which
cannot see `127.0.0.1`. That is why it gets `caznicos mcp-stdio`: a small stdio ↔ HTTP proxy built into the app
binary, which starts the app when it is not running. The snippets live in one table,
`shells/desktop/src-tauri/src/mcp/install.rs`, with the date they were last checked against each client's docs.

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

## What the user sees

- A header chip shows that an AI is connected and pulses on activity.
- Every call is listed in the activity feed with its arguments and result.
- With **Follow AI** on (the default) the app switches to the tab a call affects.
- `firmware_flash` and other destructive actions ask the user in the app before they run.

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
call, 180 s for flashing), client setup (`install.rs`) and the stdio proxy (`stdio.rs`);
`shells/desktop/src/mcp-host.ts` is the webview half. When a call times out, the bridge sends "mcp:cancel" and the
webview withdraws a confirmation the call is still waiting for, so the action cannot run later.
