# What is left

The work still open on this build, ordered, plus what has been decided against so it is not
re-proposed. Everything else this document once described has either been built — paging,
elision, a pager that outlives the toolbox — or turned out to describe a tool this build does
not have.

## 0. One CLI defect, fixed

Found by driving four agents from a shell at 0.5.1, re-checked against 0.7.3 and again
against this tree by grepping the source rather than the binary, so the claim below is
about the code and not about a release note. It named the observable, because it was
otherwise easy to read as intended behaviour.

- **`--agent` was persistent when it read as per-run.** `--agent` was documented as "agent to
  use" and behaved as "agent to use from now on": `pu models --agent X` silently re-pointed
  what the next bare `pu ask` ran on, and a *failed* run wrote it too.

Fixed in `433e12a` by deleting the flag rather than by splitting it, because the diagnosis in
the first draft was too generous to the feature: it assumed there were several agents and the
bug was which one won. There is one. `LoadAgentConfig` returns one entry, and `Initialize`
loaded exactly that one, so `--agent` had precisely two reachable outcomes — the name already
in force, or `throw GenericError("Requested agent is not configured: ...")`. The flag offered a
selection that could not select. It became a `SetRunAgent`/`SetWorkspaceAgent` split only if a
second agent ever exists to split between; until then the honest fix is its absence.

**What it leaves standing, and why it should stay that way.** A session still records
`spec.agent_name`, and `Initialize` still corrects a session whose name the file no longer has.
That is not the defect returning: the only way a stored name can differ from the file's is that
the agent was renamed, so the value is a leftover rather than a choice. It is warned about and
overwritten. `ConfiguredBackend` no longer reads the session at all — it reaches the entry
through the index, so a `SwitchBackend` that rewrites the entry in place is what every later
read sees.

**`delegate --agent` stays**, and the distinction is the one worth remembering. There the name
is the request — which agent the child runtime should ask — and the child is discarded with its
answer, so nothing it chose outlives it. A flag may name an agent when the thing it names is
about to end. That is a different claim from "this process should run as X", which is the claim
one file removes.

What was wrong with the first draft of this section is worth recording too, because the mistake
was methodological: `ask` has passed `ephemeral = true` since it was written, and
`models`/`probe` never wrote `.pu/session.json` at all — the file those runs left was
`.pu/logs/pu.log`, which is the log doing its job. Measuring the directory rather than reading
the call site produced the wrong claim. The write that did matter was `spec.agent_name` inside
`Initialize`, and it was found by reading `runtime.cpp`, not by listing files.

- **`ask` appending to the conversation** — not a defect; `ask` never accumulated a session.
- **Read-only commands writing a session** — not reproducible as described, but the save was
  unconditional, so it now skips a run whose message graph is empty.
- **A prompt starting with `/`** — `ProcessInput` takes `commands`, and `ask` passes false:
  one question, and `/tmp/report.txt` is an ordinary thing to ask about.
- **No stdin prompt** — a non-terminal stdin is the prompt, and `-` reads it too.

The original evidence — commands, outputs, and the paths that have moved since — went with
the archive document; it is in git history.

## 1. What a request carries

A transcript grows in two ways, and the projection answers both:

| Pool | Grows with | Bounded today |
|---|---|---|
| prose — user text, `content`, `reasoning` | turns | no, and deliberately |
| observations — `ToolPayload::content` | bytes read | yes: page cap + supersession |

Two tiers, applied per node, monotone — a decision may only move down:

| Tier | What survives | Enters when |
|---|---|---|
| live | the whole text | newest run for its source, or a page read deliberately after |
| receipt | verdict, `page`, `buffer`, `extent`, `superseded_by` | a newer run of the same source was read |
| tombstone | `success`, `blocked`, `error`, `refusal`, `stored`, `buffer.{id,source}`, `elided` — no cursor | it is a superseded receipt and more than the newest six receipts are |

All three exist. The receipt is `paging::SupersededReceipt`; the tombstone is
`paging::TombstonedReceipt`, spent by `TombstoneOldReceipts` in `src/session/request.cpp`. The
tombstone is worth its ~15 tokens because what stops a model repeating a failed approach is
knowing it tried: **compress along the body axis, never along the argv/verdict axis.**

Neither tier removes a message, so the transcript that reaches the model is the transcript that
was stored — same order, same length. That is not an oversight. A turn that no longer fits is a
turn the caller should have delegated rather than a turn the projection should have cut: a
subagent answers the question in its own context and hands back the conclusion, which is what
keeps the bulk of the work out of this one. **No pool is bounded by deleting history.**

The entry condition is a count, not a size. A byte count cannot be turned into tokens without
the model's tokenizer, so any threshold expressed in bytes is a number nobody can check against
the window it is meant to protect. An earlier draft drove the tombstone from a byte budget
(`256 KiB` of accumulated tool output) and that was wrong twice over: the threshold could not be
checked against a window, and because the newest six results were held regardless it was not a
hard cap either. Supersession is a fact about the conversation rather than a measurement of it,
and "the newest six superseded receipts keep their cursor" is a rule that can be stated, tested
and read back. Six is not a tuned number; it is the length of a plan-and-verify cycle, and the
cost of being wrong is one round of rereading.

**A `paging` bound bounds what is kept, not what a turn costs.** The budgets in `Budget` —
`max_image_bytes`, `max_audio_bytes`, `max_payload_bytes` and the retain bound — answer "will
this store hold these bytes", so a route can refuse at `413` rather than build a body it must
then discard. They say nothing about tokens, and no threshold here should be read as one, for
the reason above: a byte figure cannot be checked against a window without the model's
tokenizer. The only token figure this build knows is the one a provider states, in
`ProviderCapabilities::max_input_tokens`, and it is advisory. Keeping the two questions apart is
what stops a byte cap from quietly becoming a budget again.

The table first said `command` and `cwd` survive the tombstone, and both are wrong as written:
a paged result is a `paging::Envelope`, and that envelope holds `page`, `buffer` and `extent` and
nothing else — no verdict, no command, no working directory. The command a model repeats is
in the assistant's `tool_calls` one message above, which the tombstone never touches. So a
tombstone keeps a `verdict` or a top-level `command` when the receipt happens to carry one (a raw
`execute_bash` result does, a page does not) and otherwise keeps what the envelope has. This
is the argv axis honoured by *not compressing what is there*, rather than by inventing a field
to preserve.

## 2. The queue

1. ~~**A per-turn budget in the projection** (`request_bytes`, then `elided: "budget"`).~~ Done,
   then undone deliberately. The projection is the right place for this work — it is pure and
   rewind-safe — and it is where the tiers now live. But the *budget* framing was removed: what
   drives a receipt down a tier is supersession, not a byte count. See §1 for why a byte
   threshold was the wrong measure. Nothing was removed from the history to achieve this — a
   receipt keeps its place and loses only the cursor.
2. ~~**`find` over a retained buffer.**~~ Done. `execute_bash` takes `query`, which searches
   the stored run without executing anything and reports each hit with its own line number so
   it can be followed up with `at`. It is a substring search rather than the predicate form
   sketched here, because a regex dialect inside a tool that already has a shell is a second
   language with its own bugs; a model that wants a pattern can run `grep`. The count-plus-range
   answer also landed: a search reports `found`/`shown`/`truncated` rather than pretending to be
   a page, because a noisy match set is not a window onto anything.
3. ~~**`page` reaches the transcript a person reads.**~~ Done. `on_end` drops the envelope, so
   a page of a 3500-line log looked exactly like a whole answer; `block-tool.js` now renders
   `lines A–B of N` and, when something was dropped, which end was kept, and `history.js`
   carries `page` through replay so a replayed turn draws like a live one. The JavaScript
   itself is unverified: this machine has no JS runtime, so the field names were traced from
   `paging.cpp` to `block-tool.js` by hand and the wire contract is covered by a serve-stack
   test, but nothing has parsed or executed the front end. `attachment.js` joined the same
   list for the same reason — it was syntax-checked and its call sites traced, and it has
   never drawn a picture in a browser.
4. ~~**One payload bound serving every medium.**~~ Done. `Budget` divided one number between a
   screenshot and a recording, which differ by an order of magnitude, so the single figure had
   to be chosen for the larger and a picture could arrive at a bound sized for audio. Each
   medium now has its own, chosen by media type in one place: `Pager::PayloadBound(media_type)`
   is the question a route asks before it builds a body, and `413` answers both paths. See §1
   for why a bound here is not a token budget.
5. **`pu transcribe FILE`, which the route makes possible and nothing yet calls.** Transcription
   is reachable only as `POST /api/transcribe`, so a recording on disk needs a server started in
   front of it before it can be turned into text — found by running `pu --help` against a server
   that transcribes perfectly well and finding no word for it. The pieces are already apart:
   `llm::Transcribe` is the call and `GatewayTranscriptionPath` is how a product is asked whether
   it has a route, so the missing caller is a subcommand rather than a capability. It should
   print the text, not a JSON envelope: what the run produced is one string, and a caller that
   wants the envelope can ask the route.

Both are measured by `usage.prompt_tokens` per turn and `tool_call_count` per turn.

## 3. Two rungs further out

**A process layer first.** `exec::Run` merges stderr into text and cannot carry a binary frame;
a child with two binary pipes and a killable lifetime is the shared prerequisite for both of
the following, so it is built once.

**Calling a C library.** In-process `dlsym` is the obvious implementation and the wrong default:
a segfault takes the session with it, a blocking call cannot be cancelled, and a bad pointer
from the model corrupts the harness's heap. So a worker process per library: `fork` per call by
default (copy-on-write, ~0.5 ms, crash isolation for free), a long-lived stateful worker only
for libraries that need handles. The surface is three tools — `lib.list` with a query,
`lib.describe` for one symbol on demand, `lib.call` taking a batch — because every tool schema
is sent on every turn, and a catalogue of 400 functions in the system prompt is the thing this
design exists to avoid. Bodies never travel through the model: a handle names the data, the
way a cursor names a page.

**A pty.** `forkpty` behind `tty: true` or `pu run -- <cmd>`, never the default for
`execute_bash`: a pty turns colour on, line buffering off, `isatty()` true and stdin readable,
so a program that waits for input now blocks. Set the size before the child draws, and strip
what the terminal adds (`\r` before `\n`, the echo of anything typed). On Windows, ConPTY is
the part with no prior art in this tree.

## 4. Reading a terminal: drafted, not scheduled

Three facts decide all of it, and they are not going to change:

1. the screen is not in the kernel — the grid and scrollback live in the emulator's memory;
2. a pty master has exactly one consumer, so duplicating the fd is a takeover, not an
   observation;
3. the screen is a pure function of the byte stream, so replaying it through our own parser is
   the correct way to see what a user sees.

The ranking that follows: a relay pty for the general case, shell hook and D-Bus identity
always on, an eBPF uprobe only when a live tab must be watched without a restart, and no
`ptrace`/`pidfd_getfd` reading of an emulator's internals at all. The first target is tmux,
because "page position" cannot come from Konsole and `capture-pane -e` gives the composed grid
with colour — a user scrolled up 200 lines is the strongest intent signal available. A field
with no reader is absent, not defaulted.

None of this is scheduled. What it would need: pty capture, a tmux provider, a shell hook, a
Konsole identity read. The protocol to resume from rather than restart is line-delimited JSON
on stdio, a closed field vocabulary, one snapshot per turn, merged by field.

## 5. Not to build

- **Transcription through `delegate`.** The tempting unification is that a recording is just
  another medium a child agent could be asked about, and it is wrong in three ways that do not
  go away with implementation. A delegated turn returns `result.answer`, which is a conclusion
  the child chose to give; dictation has to return verbatim words, and there is no place in the
  delegation result for "these are the words" as distinct from "this is the point". The result
  type has no "no audio model" failure either — a gateway with no transcription route arrives
  as the generic "answered with nothing. Ask again in more specific terms", which is advice the
  caller cannot act on. And `transcribesHere()` has to answer whether this backend transcribes
  *without spending a turn*, which is a capability question a delegation cannot answer. The
  route is its own thing: `POST /api/transcribe`, `llm::Transcribe`, and
  `GatewayTranscriptionPath`. The model separates (an audio model is not a chat model) without
  the delegation mechanism being involved, which was the actual reason to want it.
- **A route per input medium.** Picture and recording are two ordinary words and would suggest
  `POST /api/image` beside `/api/transcribe`. They are not the same kind of thing: an
  attachment's bytes reach the model unchanged and only have to survive the page bound, while a
  transcription's bytes become text and never reach the model at all. One route for "bytes the
  model will see" (`/api/attachment`) and one for "bytes that will be turned into words" is the
  pair that matches what each does. A third route would be a third thing to keep in step.
- **`kVideo` and `kCamera` block kinds.** An input kind should be a medium the projection can
  bound and a provider can consume. Nothing consumes a video frame or a camera feed today, and
  the `image` block already carries what a provider that takes pictures takes. The camera is a
  source, not a medium: a still from it is `image`, a clip is not something any configured
  gateway accepts. Adding the kinds now would add rows to an enum with no reader, which is the
  same mistake §4 refuses for terminal fields.
- **Audio folded into `kFile`.** A recording is not a file to be read later; `transcribe` turns
  it into words the moment it arrives, so the block that holds it is a channel with a distinct
  lifetime rather than a handle a tool may open later. Sharing the block would mean `read_file`
  could hand a model raw PCM, which no gateway takes.
- **Continuous input, now.** A camera or a microphone that keeps producing is a different shape
  of contract — a stream with backpressure and a stop, rather than one request and one answer.
  Worth building once a real multimodal model is running, so the shape is decided by something
  that consumes it; nothing here should be built on a guess about that shape.
- **A templated `Viewport<T>`.** `Slice` returns bytes and the envelope is JSON; a template
  argument would leak into the wire format.
- **A tool per library, or schemas generated from headers.** The transport sends every schema
  every turn, and `RegisterTool` would mangle 400 names into `lib_foo_1`, `lib_foo_2`.
- **Image tiles.** Leave the unit in the enum for a uniform envelope; nothing consumes a crop.
- **Two message lanes.** The protocol rejects an orphan `tool` message, so the smallest legal
  removal unit is the pair, and the merge point would be this projection one indirection later.
- **Summarising per turn.** Nondeterministic, latency-doubling, cache-hostile, untestable. If a
  summariser is ever added: labelled, reversible through a cursor, computed once.
- **A token budget enforced by counting.** See §2.1: substitute, do not guess.
- **Scraping another process's pty, OCR of a screenshot, a global pointer→cell map, Konsole
  plugins, `TIOCSTI`.** Each buys back a computation worth doing properly, at a privacy or a
  version-lock cost.

