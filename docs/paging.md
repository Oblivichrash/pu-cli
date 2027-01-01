# Paged tool output

A command can print more than a turn can carry. `execute_bash` therefore answers with one page of what the command printed, and keeps the rest where a later call reads it without running the command again.

## What one call returns

Beside the usual `success`/`output`/`error`/`exit_code`, a result carries three things a model reads and one it does not: `lines` (where this page sits, numbered over the command's whole output, so a page says where it is even when the buffer holds one end of it), `stored` (what survived — `printed`, `kept`, `dropped`, `kept_from`, and the same account in bytes, since lines let a model follow hits and read from the end while bytes answer its context cost), `read_more` (absent when the whole output is in hand; otherwise the two ways to see more and the range they reach) and `buffer` (`id`, `source`, `rank` — for the machine, not the model).

`buffer.source` names the question — the command and the directory — so two runs of one command share a source, and `rank` says how late the run was, which is what makes one page supersede another. It is present because `OriginOf` reads it to know whether a newer run replaced this one; a model is never told to read it.

`at` says where to read: omitting it runs the command and starts at its last line, `head` runs it and starts at the first, and a line number reads the stored output without running anything. `query` searches that stored output; `limit` asks for a number of lines, clamped to `max_lines`.

Page sizes match a terminal window, not a token count: `page_lines` and `page_bytes` are owned by [`paging`](configuration.md#paging) and written into `agents.json` by the setup wizard. The byte bound exists because a line count alone is not a size — one two-megabyte minified JSON line would be the whole context. A single line wider than the byte bound is still shown, since one line is the smallest page there is and an empty page cannot be told from a command that printed nothing.

## Reading stored output needs no command

The line number names the newest run, because that is the only run a model that just saw a truncated result can mean, and restating a 200-character command to read page two would be a second source of truth that can only disagree with the first. `query` returns matching lines of the newest run with `context` lines either side, each prefixed by its line number for follow-up with `at`; it is substring search (a model wanting regex can run `grep`), and a miss names how much was dropped so truncation does not read as absence.

**Reading never re-runs the command and never replaces what is stored.** Only running a new command stores a new run, so a model may read as much of one command's output as it needs before running the next.

A stored run expires only when it is dropped — the last `retain_buffers` runs within `retain_bytes`. The buffers belong to the runtime, not to a tool, so a page still reads after the toolbox is rebuilt, which is what switching model or agent does. A buffer id carries the mark of the pager that stored it, so a cursor written by an earlier process finds nothing here rather than a namesake.

## A turn keeps one page per source

Every tool result is stored in the conversation and sent again on every later turn, so a page left as it was would cost its lines again and again. The request is therefore built by a projection that replaces a page whose source has been run again since — a superseded page keeps its `lines` and `buffer` and gains `superseded_by`.

A page goes only when a *newer run* of the same source was answered after it: a run's own second page stays, because pages of one log are complementary rather than successive, and so does a page the model paged back to on purpose. The older buffer is still stored, so `superseded_by` comes with the way back. The graph is untouched — this happens while the request is assembled, so rewinding, saving and reloading all still see the full transcript.

Which page came from which run is a fact about a receipt, so it is stored with one: the session node carries `origin` (`source`, `buffer`, `rank`), written when the result enters the conversation and read back on load, so the projection compares that field instead of parsing each receipt's text on every turn. What this does not bound is a conversation that runs many *different* commands, or one whose prompts and replies grow on their own; pages accumulate — see [limitations.md](limitations.md).

## A payload is stored, not paged

The pager holds one other kind of buffer: the bytes a message carries rather than text a command printed. `Pager::Attach` stores them under `retain_payload_bytes` and refuses anything over `max_payload_bytes`, both in the `payloads` block of `agents.json`, because one bound shared with command output would let a screenshot evict the log a model is still reading. A payload has no lines, no page and no cursor, so anything that pages reads `IsPayload()` before it reads a line, and a message keeps only the buffer's id.
