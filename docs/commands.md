# Commands

Every command runs as if started in `-C DIR`, if given. A `.pu/` directory carries its own
configuration, session, and sandbox. Every command exits with one of the statuses in
[errors.md](errors.md).

| Command | What it answers |
|---|---|
| `pu ask [--image PIC] [--file FILE] ["PROMPT" \| -]` | One turn with no memory. A piped stdin is the prompt; `--image` and `--file` may be repeated. |
| `pu chat [--image PIC] [--file FILE]` | A persistent conversation with `/commands`; the flags attach a file to the first turn. |
| `pu delegate --agent NAME "..."` | One question put to another agent in a child runtime. The only command that names an agent. |
| `pu agents [--json]` | The configured agent and which one answers. |
| `pu models [--vendor GW] [--model M] [--detail ids\|caps] [--entry ID] [--verify]` | What the active vendor offers, one model, or an `agents.json` entry. |
| `pu probe [--vendor G] [--model M]` | A vendor's raw stream and field names; a developer tool kept out of `pu --help`. |
| `pu check [--config PATH]` | What `agents.json` resolves to, without contacting a provider. |
| `pu setup` | Write `./.pu/agents.json` interactively. |
| `pu serve [--bind ADDR] [--port N]` | The local Web UI and WebSocket. |
| `pu sse URL [--format text\|json\|raw]` | Events from any `text/event-stream` endpoint. |

`ask` does not write the session. `chat` does; `/rewind` and `/endpoint` are chat commands.
A prompt may be an argument, piped stdin, or `-` for stdin.

`delegate` is the command-line form of the model's `ask_dir` tool: the question is the whole of
the child turn, and only the answer returns. `--agent` names a child directory whose
`.pu/agents.json` names that same agent; a directory named by `ask_dir` must already carry its own
`.pu/agents.json`, and nothing creates it. The child gets one hop and no `ask_dir` of its own.

A minimal child file is:

```json
{
  "name": "reviewer",
  "endpoint": { "vendor": "ollama", "protocol": "ollama-native", "model": "qwen2.5:2b" }
}
```

Files attached with `--image` or `--file` are stored in the pager; the transcript keeps their
ids. See [paging.md](paging.md). Each vendor sends the bytes in its own format; see
[providers.md](providers.md).

## Standalone tools

Installing `pu` also installs these binaries. Each runs the same implementation as the
matching subcommand.

| Tool | Same as | Needs |
|---|---|---|
| `pu-sse URL [--format text\|json\|raw]` | `pu sse` | Only the URL |
| `pu-probe [--vendor G] [--model M]` | `pu probe` | `agents.json` for the vendor |
| `pu-models [--vendor G] [--detail ids\|caps] [--entry ID] [--verify]` | `pu models` | `agents.json` for the vendor |

They avoid opening a session. `pu-models --entry` prints an `agents.json` entry ready to paste;
`--verify` asks each listed model for one token and exits non-zero if any stays silent.

`pu --help` lists the common flags and the commands; `pu <command> --help` prints a command's
own page. `--show-usage` on `ask` and `chat` writes token counts and price to stderr.
