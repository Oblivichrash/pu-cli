# Paged tool output

A command can print more than a turn can carry. `execute_bash` therefore answers with one page of what the command printed, and keeps the rest where a later call reads it without running the command again.

## What one call returns

Beside the usual `success`/`output`/`error`/`exit_code`, a result carries three things a model reads and one it does not:

```json
"lines":  {"first": 3401, "last": 3520, "of": 3520},
"stored": {"printed": 3520, "kept": 240, "dropped": 3280,
           "printed_bytes": 148224, "kept_bytes": 9871, "kept_from": "the end"},
"read_more": {"how": "call execute_bash again with at=<line number>, or with query=<text>...",
              "covered": {"first": 0, "last": 240}},
"buffer": {"id": "o3f2a1c4-1", "source": "s3f2a1c4", "rank": 7}
```

- **`lines`** is where this page sits. `first`/`last` number the lines of the command's whole output, so a page says where it is even when the buffer holds one end of it, and `of` is how many lines the command printed.
- **`stored`** is how much survived. `printed` is what the command printed, `kept` what the buffer kept, `dropped` the difference, and `kept_from` whether the kept lines are the start or the end of the output, so a model can tell whether the text it wants is gone rather than merely further down.
- **`printed_bytes`/`kept_bytes`** are the same account in bytes: lines let a model follow hits and read from the end, while bytes answer its context cost (a 200-line JSON dump and a 200-line source file differ). `kept_bytes` is the buffer's size, not the shown page's.
- **`read_more`** is absent when the whole output is in hand. When it is present it names the two ways to see more, and the range of lines they can reach.
- **`buffer`** is for the machine, not the model. `id` names the run, `source` names the question — the command and the directory — so two runs of one command share a source, and `rank` says how late the run was, which is what makes one page supersede another. It is present because `OriginOf` reads it to know whether a newer run replaced this one; a model is never told to read it.

`at` says where to read: omitting it runs the command and starts at its last line, `head` runs it and starts at the first, and a line number reads the stored output without running anything. `query` searches that stored output. `limit` asks for a number of lines, clamped to `max_lines`.

## A page is sized like a terminal window

Page sizes match a terminal window, not a token count: `page_lines` and `page_bytes` are owned by [`paging`](configuration.md#paging) and are written into `agents.json` by the setup wizard; absent means unset, not a C++ default. The byte bound exists because a line count alone is not a size — one two-megabyte minified JSON line would be the whole context. A single line wider than the byte bound is still shown, since one line is the smallest page there is and an empty page cannot be told from a command that printed nothing.

## Reading stored output needs no command

`at: "3281"` reads from that line. The line number names the newest run, because that is the only run a model that just saw a truncated result can mean, and restating a 200-character command to read page two would be a second source of truth that can only disagree with the first.

`query: "error"` returns matching lines of the newest run with `context` lines either side, each prefixed by its line number for follow-up with `at`. It is substring search (a model wanting regex can run `grep`); a miss names how much was dropped so truncation does not read as absence.

Two limits follow from the store being a store:

- **Reading never re-runs the command and never replaces what is stored.** Only running a new command stores a new run, so a model may read as much of one command's output as it needs before running the next.
- **A stored run expires only when it is dropped** — the last `retain_buffers` runs within `retain_bytes`, both configurable under [`paging`](configuration.md#paging). The buffers belong to the runtime, not to a tool, so a page still reads after the toolbox is rebuilt, which is what switching model or agent does. A buffer id carries the mark of the pager that stored it, so a cursor written by an earlier process finds nothing here rather than a namesake. A line number whose run is gone is refused.

## A turn keeps one page per source

Every tool result is stored in the conversation and sent again on every later turn. A page left as it was would therefore cost its lines again and again, and a model that pages ten times would fill a context with nine pages it has already read.

So the request is built by a projection that replaces a page whose source has been run again since:

```json
{"success": true, "output": "", "superseded_by": "o9",
 "lines": {"first": 1, "last": 120, "of": 120},
 "buffer": {"id": "o7", "source": "s3f2a1c4"}}
```

- a page goes only when a *newer run* of the same source was answered after it. A run's own second page stays, because pages of one log are complementary rather than successive, and so does a page the model paged back to on purpose
- the older buffer is still stored, so `superseded_by` comes with the way back: read it again by its line number
- the graph is untouched. This happens while the request is assembled, so rewinding, saving and reloading all still see the full transcript

Which page came from which run is a fact about a receipt, so it is stored with one: the session node carries `origin` (`source`, `buffer`, `rank`), written when the result enters the conversation and read back on load. The projection compares that field instead of parsing each receipt's text on every turn.

What this does not bound is a conversation that runs many *different* commands, or one whose prompts and replies grow on their own. Each such run keeps one page, and the pages accumulate — see [Known Limitations](limitations.md).

## A payload is stored, not paged

The pager holds one other kind of buffer: the bytes a message carries rather than text a command printed. `Pager::Attach` stores them under `retain_payload_bytes` and refuses anything over `max_payload_bytes`, both in the same `paging` block as the numbers above, because the reason is the same one — one bound shared with command output would let a screenshot evict the log a model is still reading.

A payload has no lines, no page and no cursor, so anything that pages reads `IsPayload()` before it reads a line, and a message keeps only the buffer's id. What a product is sent is that buffer's bytes encoded for its own protocol, which is [providers.md](providers.md)'s question rather than this document's.
