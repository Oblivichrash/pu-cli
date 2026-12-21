# Commands

Every command runs as if started in `-C DIR`, if given. A `.pu/` directory carries its own configuration, session, and sandbox. Every command exits with one of the statuses in [errors.md](errors.md).

| Command | What it answers |
|---|---|
| `pu ask [--image PIC] [--file FILE] ["PROMPT" \| -]` | One turn with no memory. A piped stdin is the prompt; `--image` and `--file` may be repeated. |
| `pu chat [--image PIC] [--file FILE]` | A persistent conversation with `/commands`; the flags attach a file to the first turn. |
| `pu delegate --agent NAME "..."` | One question put to another agent in a child runtime. The only command that names an agent. |
| `pu agents [--json]` | The configured agent and which one answers. |
| `pu models [--product GW] [--model M] [--detail ids\|caps] [--entry ID] [--verify]` | What the active product offers, one model, or an `agents.json` entry. |
| `pu probe [--product G] [--model M]` | A product's raw stream and field names; a developer tool kept out of `pu --help`. |
| `pu check [--config PATH]` | What `agents.json` resolves to, without contacting a provider. |
| `pu setup` | Write `./.pu/agents.json` interactively. |
| `pu serve [--bind ADDR] [--port N]` | The local Web UI and WebSocket. |
| `pu sse URL [--format text\|json\|raw]` | Events from any `text/event-stream` endpoint. |

`ask` does not write the session. `chat` does; `/rewind` and `/model-binding` are chat commands. A prompt may be an argument, piped stdin, or `-` for stdin.

`pu agents` answers with the configured agent: its `name`, its `description`, the `product` that answers it and the `model` it names. Without `--json` the same four facts are printed as lines; with it they are one object, `{"name", "description", "product", "model"}`, and a workspace with no agent answers `null`. The chat command `/agents` prints the same lines.

`delegate` is the command-line form of the model's `ask_dir` tool: the question is the whole of the child turn, and only the answer returns. `--agent` names a child directory whose `.pu/agents.json` names that same agent; a directory named by `ask_dir` must already carry its own `.pu/agents.json`, and nothing creates it. The child gets one hop and no `ask_dir` of its own.

Several agents run side by side as several workspaces: each directory is one agent with its own `.pu/agents.json`, and each workspace that wants a page runs its own `pu serve --port N` -- one port per agent, one page per agent. The workspaces connect through delegation: the parent's `delegates` names the child directory, and the child's `delegation: "open"` says it accepts the call; both sides must agree, and [design/multi-agent.md](design/multi-agent.md) owns the model.

A service workspace is just another directory here. Any OpenAI-compatible local service can be a child: its own `.pu/agents.json` names the route, opens `delegation`, and binds the service's base URL; the parent names that child in `delegates` to ask it with `pu delegate --agent NAME "..."`. Direct WorkBuddy access does not require such a service; see [workbuddy-upstream.md](design/workbuddy-upstream.md).

A minimal child file is:

```json
{
  "name": "reviewer",
  "model_binding": { "product": "ollama", "protocol": "ollama-native", "model": "qwen2.5:2b" }
}
```

Images attached with `--image` are stored in the pager and sent on routes that carry pictures; the transcript keeps their ids. Files attached with `--file` are sent by the Anthropic messages route as document blocks; another route refuses the file instead of dropping it. See [paging.md](paging.md), [providers.md](providers.md) and [limitations.md](limitations.md).

`/reasoning` shows or changes the session reasoning effort; `/reasoning budget N` changes a budget route. `pu --help` lists the common flags and the commands; `pu <command> --help` prints a command's own page. `pu sse` takes a bare URL and raw headers, so it needs no `agents.json` and opens no session; a request to a configured product belongs to `pu probe`. `ask` and `chat` write live tool progress to stderr while stdout stays the answer; `--show-usage` adds token counts, price and turn duration to stderr.
