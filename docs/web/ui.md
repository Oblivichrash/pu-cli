# The Web UI

The page `pu serve` hands out: the modules it is built from, and how the files reach a
browser. The socket protocol and the REST routes are in [api.md](api.md); this
document owns what the page itself is.

## Browser modules

The page is plain scripts with no build step, so the load order in `web/index.html` *is*
the dependency order and every module's entry points are globals. The first script is
`web/input/approval.js`; `web/core/state.js` owns the one mutable object, `PU`: the socket,
the origin it talks to, the streaming flags, the assistant message being written, the chain
length, and the composer's elements. Every other module reads and writes `PU` rather than
keeping a copy, so a fact has exactly one home and no module has to be told about another's.

`PU.self` is the address every request and the socket are built from, and it is never
unknown: a page was served by a server, so `origin` starts as the address that served this
document. `/api/session` supplies the workspace name shown in the header, so a page never
keeps a second copy of the machine's server list.

The files are grouped by responsibility under `web/`, but the directories are only a
map: the browser sees classic scripts sharing one global scope. Moving a file means updating
`web/index.html` without changing the order; the CMake asset dependency and the page-rule
test also read the tree, so a new module has to be visible to both.

| File | Owns |
| :--- | :--- |
| `web/core/state.js` | The `PU` object, the connection dot's state, and the small shared tables derived from server answers |
| `web/core/api.js` | The page's one way out: `fetchJson`/`postJson` over `PU.self.origin`, and `ApiError`, which keeps the status a refusal arrived with. A caller that cannot tell `403` from a dropped connection cannot say which happened |
| `web/blocks/block-thinking.js`, `web/blocks/block-tool.js` | The block custom elements and their own drawing |
| `web/blocks/blocks.js` | The block kinds, and which kind a tool call is drawn as |
| `web/blocks/block-node.js` | Picking the element a block type becomes, and the folding a block shares |
| `web/blocks/message.js` | The frame around a message: role label, container, the press a reader makes on one — a user turn goes back into the composer to be edited, an assistant turn goes to the clipboard — and the guards that keep that press from firing on a link, a tool card, or a passage the reader has selected. A press that acted silently would look like nothing happened, so a copy with no text to copy says so in a system message |
| `web/blocks/attachment.js` | What a message carries besides its words, drawn under them: `renderAttachments`, with `picture` for what a browser can show and `fileChip` — a name and a size — for what it cannot, since a broken image reads as a bug rather than as a file nobody can draw. The bytes are not in the transcript: a block names a pager buffer and `/api/attachment` is the one place that answers with them, which keeps a four-megabyte reply from being fetched and re-parsed on every reload |
| `web/input/attach-input.js` | The three ways a message gains a file — paste, drop, the paperclip — all ending in `addFile`, so the one place that uploads is the one place a change to the upload looks at. The bytes go up as they arrive and the `run` frame carries only the ids the server handed back: a turn's frame stays as small as its words. What may be chosen is `refreshAttachCapabilities`, which reads `/api/capabilities` and sets both the filter `attachableType` applies and the picker's `accept`: the vendor says what it carries, and a list kept here would be a second copy of the vendor table. An answer that has not arrived yet lets everything through, because the turn is where a vendor refuses what it cannot carry and a page guessing first is the opinion that gets it wrong |
| `web/input/voice-input.js` | Dictation, as the fourth way in and the only one that produces words: the page records a clip, `POST /api/transcribe` turns it into text, and that text goes into the field, so the sentence then travels the same path a typed one does and no frame, block kind, or stored byte changes. The recording is dropped; the model never sees it. Recording is done here rather than by the browser's `SpeechRecognition` because that one is cloud-backed in Chrome and Edge, and a page attached to a local server has no business sending the reader's voice elsewhere. `MediaRecorder` is not used either — it yields webm/opus, and the server reads wav, mp3 or flac — so the page assembles 16 kHz mono PCM and sends it itself. Where the endpoint has no audio model the button is removed rather than left broken |
| `web/stream/transcript.js` | The assistant message in flight, block patching, the chunk handlers |
| `web/input/approval.js` | The card above the composer while a tool call waits for an answer |
| `web/shell/panel.js` | What the page draws from the server's answer: the vendor and the model as two separate readings in the status bar (two, because they are two choices side by side, and a press on one must not be read as a press on the other), the tool list, and the usage reading. Tooltips carry the protocol and address on the vendor, catalogue status, summary, capabilities, context source and credits on the model, and this turn's figures plus the conversation's total on usage. A tooltip reports and never instructs: nothing says where to change a value, because the sheet and `/thinking` are both ways in and a hover is not the place to name one. The thinking reading is drawn but hidden -- the level is a word the model answers, not a decision the status line helps with |
| `web/core/notice.js` | The strip above the composer |
| `web/blocks/history.js` | Folding stored messages back into the bubbles a reader saw |
| `web/stream/ws.js` | The socket, built from `PU.self.origin`, its reconnect policy, the frame dispatch table |
| `web/shell/session.js` | The REST calls: session, history, thinking, agents, endpoint writes, rewind, and the model catalogue. A catalogue is read once per vendor and protocol, a failure is remembered rather than retried on every redraw, and the route the page asks about is the one the configure dialog would save |
| `web/shell/vendor.js` | The configuration sheet's endpoint half: which vendor and protocol answer, the address it is reached at, which model answers, and how — temperature, thinking, max tokens, top P, seed, context window. The sheet fills from what is in force on every open, and one Save writes all of it through `POST /api/endpoint`; it closes only when the server took the answers, because a sheet that closed on a refusal would leave the reader believing a change that was never made |
| `web/shell/config.js` | The configuration sheet: everything the reader writes rather than reads, opened from the gear in the header. It holds the endpoint half, the session settings that are not a model's (the sandbox, the forbidden patterns, the approval list) and the tool list. It is a `<dialog>`, so the focus trap and Escape come from the browser |
| `web/input/composer.js` | The composer and everything it starts: the press's mark (an arrow while a turn is the thing the press would start, a square while one is running and the press would end it), the field growing to its own text, the one place a turn is sent from, and the edit flow — `beginEdit`, `cancelEdit`, `setComposerMode`, `sendEdit` — since an edit is a send whose text is a step back |
| `web/app.js` | The element lookups and the start-up order, and nothing else |

A transcript block and its element are separate things: the block is plain data (`id`,
`kind`, `text`, `children`, `collapsed`, …) and the element is a custom element that
draws itself from it on connect. `sync(block)` is the only way in, so a patch and a
first paint take the same path, and the coalesced re-render in `web/stream/transcript.js` only
has to decide *which* blocks bear re-reading rather than how to draw them.

**One button, one mark.** The send control is an SVG mark inside a filled accent circle in the
field's lower right corner, not a word beside it: a block of text was the loudest thing on a page
whose messages are paper and hairline, and it took a width the field could have used. The circle is
the one filled shape on the page, which is what makes a glyph in a corner read as something to
press rather than something to look at — an arrow is a direction, not a block of text, and a ring
around it is the form every send control takes. The mark itself is Lucide's `arrow-up` on the
library's own 24-unit grid, the same grid the gear in the header is drawn on, so the two controls
read as one hand. The grid and the hand are shared but not the scale: the gear is set to the 14-15px
of the text beside it, while this mark is cut at 16px — smaller than the 24px it was when it stood
alone, because inside a 28px ring a 24px arrow pressed against the edge and made the circle look
like a sticker; at 16px it keeps a ring's worth of light around it. The ratio of mark to ring is
what is held constant, not either figure alone: a filled disc reads heavier than an open glyph, so
the ring came down with the arrow rather than staying at the size a glyph would have needed. The gear, by the same reading,
is not boxed — nothing else in the header is, and a frame around the one control drew a border
round a single word. While a turn is in flight the arrow gives way to a solid square — the
press that ends a turn is the same press, so the mark says what the *next* press does rather than
adding a second control. The square is filled and not
outlined for the same reason it is not a circle: at this size an outline a stroke wide reads as an
empty checkbox, and `circle-stop`'s inner square collapses into a blob. The words are not gone, only
moved: the button keeps its `aria-label` (`Send`, `Stop`, `Stopping`) and its `title`, so a screen
reader and a hovering pointer still hear which press this is. From the press until the server's
`done` the square dims and the button is `disabled` — a press still on its way is refused rather
than repeated. The frame it sends is `cancel`, which ends the turn and whatever command it is
running; a reader who presses it means both, so splitting the mark would offer a choice the
protocol does not make. `renderSendButton` is the one place those states are written, so a path
that ends a turn cannot leave the mark saying something the page is not doing. It toggles the
`hidden` *attribute* rather than the property, because on an SVG element `hidden` is only an
attribute the UA sheet happens to style and assigning `false` to it leaves the mark on screen.

That re-render is deferred to the next animation frame, so a fast stream costs one paint
rather than one per chunk — which makes the frame a thing that can be *owed*. Two rules
follow from it, and both are load-bearing:

- **Anything that stops the bubble being the live one draws first.** `done` arrives in the
  same tick as the last chunk, so a turn ended without a flush leaves its final text in the
  block list and nothing on the page: what a reader sees is a prefix of the answer the store
  holds, which is why a reload shows the rest and nothing looks wrong from the server's side.
  `finishAssistantMessage()` therefore flushes, and the paths that discard the bubble
  (`removeCurrentAssistantMessage`, an error frame, a server switch) cancel it instead.
- **A hidden tab is not painted**, so a redraw it is holding is delivered only when the reader
  comes back, and the reply stops at the point they left it until then. The page flushes on
  `visibilitychange` as it goes out of sight, so the DOM is current at the moment painting stops
  rather than at the moment it resumes.

The block list is a timeline, in the order the turn happened. Reasoning is shown as
one block per reasoning block the provider emitted: a new provider block opens a new
sibling, its deltas append to that block, and it is neither merged with nor split
into other blocks. Tool calls are peers of reasoning and text, not children of a
thinking block: the model emits them as separate output items, and the page draws
them where they arrived. `web/stream/transcript.js` builds this shape from the event stream and
`web/blocks/history.js` rebuilds the same order from stored messages, so a replayed history and
a live stream are one form: both read `output_blocks`, stored by C++ as the canonical
assistant stream, and a replayed tool card prefers its block's own `status`
(`pending`, `completed`, `interrupted`). Blocks are reconciled by id, so a delta
never tears down a tool card and loses its open/closed state.

Reasoning and tool calls are not the final reply, so consecutive ones are drawn in
a Web-only activity section beside the final text. The section appears with the
first such block, follows the blocks it contains, and is only a fold: each
reasoning and tool call stays an independent peer inside it, with no provider
block merged into another. The section stays open while that part of the turn
streams, and each block folds as soon as it ends; the section folds when the turn
completes, and replayed history starts folded.

A block that folds says so by setting `collapsible`, and `block-node.js` builds and
re-reads the header, the body and the arrow for it; an element that folds is not named
anywhere else.

Whether the view follows the reply is a question asked of the transcript element at the
moment of use, never a stored answer. Content grows under the reader without any scroll
event, so a flag set only by scrolling goes stale the instant a bubble is appended: it
then reads "the reader has scrolled away" while the reader is still at the bottom, and
the reply stops following for the rest of the turn. `isAtBottom()` therefore measures the
element each time it is asked, and a writer reads it *before* it appends, because the
append is the very thing that moves the content being measured. A reader who scrolls up
is left where they are; returning to the bottom resumes following with no other gesture.

**A model is a form, not a menu.** The vendor answers the question *where the turn is sent*; the
model answers *how it is answered*, and the second is more than a name — the same vendor will
answer at any temperature, at any reasoning level, under any cap, against any window. The
configuration sheet holds both questions in one place, because they are one act: pick what
answers, then adjust how it answers. Both names are menus, and for the same reason. Which
vendors exist is the build's fact, and which models a vendor serves is the catalogue's: in each
case the rows are the answer, and a name outside them is a typo the field would have to be
corrected out of. A `<datalist>` was tried for both and is not the same control — Chromium stops
offering a list once the box holds a value
the list already matches, which is exactly the state a form opens in, so the reader meets a field
that looks closed. The model menu is built from the account's whole catalogue, with any name an
agent lists but the catalogue omits appended: those are two different questions — what the account
is offered, and what one agent may run — and the menu answers the reader's, which is the first.
The model menu always lists the name in force, drawn first when the catalogue does not carry it: a
vendor answers names it does not advertise, and a catalogue that could not be read must leave the
field holding what runs rather than empty. Two controls for one answer would be the fault; one
control with the right shape is not.

A catalogue can also be empty, and that is a state the vendor states rather than a failure: one
account answers `"agents":null,"models":null`, meaning it has no models configured. A menu of
nothing is a dead end — nothing to pick and no way to type out of it — so in that case, and only
that case, the menu gives way to a box the reader names a model in, prefilled with the name in
force. `#md-error` says which of the two emptinesses it is: a catalogue that could not be read
names the failure and invites a name; a catalogue that answered and listed nothing says the
account is empty. The two controls are never both on screen, and which one holds the answer is
decided once, when the fill happens. What *is* free here is the address:
the menu's answer only fills it with that vendor's default, and the reader may then edit it — a
proxy, a local mirror, a vendor on another port. A setting left empty means the vendor's own
default and is written as `null`; clearing `temperature` restores the default rather than removing
the key, because the endpoint always answers at some temperature. The level is a menu rather than a
box and has no empty state: `auto` is the reader's word for "no level of our own" and travels as
itself, and the file spells it `default`. A refusal — `'top_p' must be above 0 and at most 1` —
keeps the form open with the reason in `#md-error`.

The sampling settings and the level are also session overrides, and an override outranks the agent
file. A save therefore writes the file *and* clears the `temperature`, `max_tokens` and `thinking`
overrides, so the value just saved is the value in force; without that second step the form would
report success while the reader went on seeing the override's value.

**The address follows the vendor.** An address is a fact about the vendor it was typed for, not
about the form, so the box is rewritten the moment the vendor menu changes: `/api/vendors` carries
each vendor's default address, and the new one replaces whatever the box held. Filling it once, from
the vendor in force, was wrong in exactly the case the form exists for — switching away from that
vendor — and it was wrong quietly. The box went on showing `http://localhost:11434` while the menu
said `deepseek`, and the save posted that address to a vendor that does not answer there: the model
was fine, the route was not, and nothing on screen said so. The box is still the reader's, so a value
they typed is theirs to keep — it is replaced only by the vendor change itself.

**A save says it is working.** Choosing an endpoint asks the new vendor what it serves before it
posts, and a vendor that cannot be reached takes the whole connect timeout to say so — ten seconds
during which a button that looked untouched would be read as one that does not work. Both save
buttons therefore take `Saving…`, `disabled` and `aria-busy="true"` for the duration and give the
label back afterwards, whether the save succeeded, was refused, or timed out. The button is also
guarded on `aria-busy`, so a second press while the first is still in flight does nothing.

**The sheet is one shape.** A `<dialog>` arrives from the browser with a 3px solid black border,
a square white box and 16px of its own padding. That is close to what this page wants and not the
same thing: black is not ink here and white is not paper, so a sheet drawn that way reads as a
different kind of object from every other surface on the page. The shape is therefore written
once, on `dialog` by element rather than by id, so a second sheet added later cannot miss it.

**The sheet does not name its agent.** It briefly ended with a line reading `Agent default`, on
the reasoning that the reader might not know which agent they are configuring. In practice the
line could only ever say one thing: a served process has exactly one session and therefore one
agent, so the name is a constant on a page whose subject is that agent, and a constant is not
information. It is gone. The name is still on the wire — `/api/session` reports `agent_name` — it
simply has no row here.

**The sheet has one Save.** The vendor, the model and the sampling settings were once two forms
with two Saves, and the seam ran through a single decision: a reader who changed the vendor and
the temperature pressed Save twice and waited twice. One Save writes the whole sheet through
`POST /api/endpoint`, which reads every field the sheet owns, and clears the three session
overrides the sheet would otherwise be pinned under. The `✕` in the corner is the sheet's only
other exit; Escape and a backdrop click remain, and neither is drawn as a button.

Two consequences worth knowing. The sheet's head is a title on its own row,
so the title style moved from `#config-title` to a `.config-title` class on all three — the same
lesson as the `dialog` rule above, in a smaller place: an id selector written for one sheet does
not reach the others. And an Escape pressed while a `<select>` has focus is still the browser's,
closing the open menu rather than the sheet, so the first Escape after opening a form may only
shut a dropdown; that is deliberate and was true before this change too.

**A one-question sheet carries no section heading.** The vendor sheet is one group title shorter
than it used to be: `Endpoint` is gone, and the two fields now sit directly under the head. A
section heading earns its line by saying what the rows beneath it are a group of, and it is only
worth reading when there is more than one group to tell apart. The model sheet has eight fields
in two kinds and so keeps `Model` and `How it answers`; the configuration sheet keeps `Session
settings` and `Tools` for the same reason. The vendor sheet has two fields of one kind, under a
head that already reads *Where the conversation goes* — a word for that repeated one line lower
organises nothing, and it was the only reason the form was taller than its contents.

**The configuration sheet names no agent.** It used to open on an `Agent` group whose single row
read the name the process was started with, and that group is gone. The reason is the one that
took `Agent default` off the endpoint fields: a process serves one agent, so the row could not
vary, and a line that cannot vary is not something the reader can act on — it was a restatement
of the identity they started the program with, in the one sheet they opened to change something.
What is left is exactly what can be changed. The name is still on the wire — `/api/session`
reports `agent_name`, and a page that wants it for a tab title or a log has it — it simply has no
row in this dialog. The `Agent` heading went with it, since a heading over nothing is worse than
the orphan row it would have introduced.

## How the page is served

The UI travels with the binary, not with the workspace the session is pointed at, so
`GetWebDir` resolves the page directory in this order and takes the first that exists:

| Order | Candidate | Why |
| :---- | :-------- | :-- |
| 1 | `$PU_WEB_DIR` | The one explicit override, for a checkout whose layout we cannot guess |
| 2 | `<executable>/web` | A build tree: the build copies the page beside the executable |
| 3 | `<executable>/../share/pu/web` | An install: the page sits under the prefix the executable was installed in, which is where `/usr/bin` and `/usr/local/bin` keep theirs |

Only the files in the page directory are served. A target that names a directory, or one that
is not there, is answered with the `404` that ends `DispatchHttpRequest`, so the route cannot be
walked to read anything outside the page directory — and a new `web/*.js` needs no change on
the server side, since the directory is the list.

The target is joined to the page directory with `operator/`, after the leading slash is
dropped and the bare `/` is mapped to `index.html`. Concatenating the strings instead
would make the result depend on whether the configured directory happens to end in a
separator, and would misreport a correctly configured but separator-less directory as a
missing page.

On macOS the executable's own path is reported by `_NSGetExecutablePath`, which fills a
buffer whose size it also reports and may leave `..` in the result, so it is resolved
before its directory is taken.
