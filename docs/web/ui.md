# The Web UI

The page `pu serve` hands out: the modules it is built from, and how the files reach a browser. The socket protocol and the REST routes are in [api.md](api.md); this document owns what the page itself is.

## Browser modules

Plain scripts, no build step: the load order in `web/index.html` *is* the dependency order and module entry points are globals (first script `web/input/approval.js`, last `web/app.js`). `web/core/state.js` owns the one mutable `PU` object (socket, origin, streaming flags, in-flight assistant message, chain length, composer elements); all other modules read/write `PU` directly. `PU.self.origin` starts as the address that served the page, and `/api/session` supplies the workspace name. Directories are only a map — moving a file updates `web/index.html` while preserving order, and a new module must also be visible to the CMake asset dependency and page-rule test.

| File | Owns |
| :--- | :--- |
| `web/core/state.js` | The `PU` object, the connection dot's state, and the small shared tables derived from server answers |
| `web/core/api.js` | The page's one way out: `fetchJson`/`postJson` over `PU.self.origin`, and `ApiError`, which keeps the status a refusal arrived with. A caller that cannot tell `403` from a dropped connection cannot say which happened |
| `web/blocks/block-thinking.js`, `web/blocks/block-tool.js` | The block custom elements and their own drawing. A text block streams as raw text and renders through `renderMarkdown` when it completes: marked draws the shape, and the math between `$` signs goes to the producted KaTeX, so a formula still arriving shows as its source rather than a half-built render |
| `web/blocks/blocks.js` | The block kinds, and which kind a tool call is drawn as |
| `web/blocks/block-node.js` | Picking the element a block type becomes, and the folding a block shares |
| `web/blocks/message.js` | Message frame: role label, container, click-to-edit (user) / click-to-copy (assistant) with guards for links, tool cards and selections; `<time>` and usage line (including reasoning tokens and unread product fields) in the assistant foot |
| `web/blocks/attachment.js` | `renderAttachments`: `picture` for displayable images, `fileChip` (name and size) otherwise. Bytes stay in the pager; a block names a buffer and `/api/attachment` serves it |
| `web/input/attach-input.js` | Paste, drop and paperclip all funnel into `addFile`; uploaded bytes are replaced by server ids in the `run` frame. `refreshAttachCapabilities` reads `/api/capabilities` to set `attachableType` and the picker's `accept` (no local copy of the product table; pending capabilities let everything through) |
| `web/stream/transcript.js` | The assistant message in flight, block patching, the chunk handlers |
| `web/input/approval.js` | The card above the composer while a tool call waits for an answer |
| `web/shell/panel.js` | Status bar (separate product and model controls, tool list, usage reading against session spend and context window, tooltips with catalogue/capability/credit facts; hidden reasoning reading) |
| `web/core/notice.js` | The strip above the composer |
| `web/blocks/history.js` | Folding stored messages back into the bubbles a reader saw |
| `web/stream/ws.js` | The socket, built from `PU.self.origin`, its reconnect policy, the frame dispatch table |
| `web/shell/session.js` | The REST calls: session, history, reasoning settings, agents, model binding writes, rewind, and the model catalogue. A catalogue is read once per product and protocol, a failure is remembered rather than retried on every redraw, and the route the page asks about is the one the configure dialog would save |
| `web/shell/product.js` | Model-binding half of the configuration sheet: product, protocol, address, model and sampling/reasoning/context fields. Reasoning menu uses model catalogue levels when available, else the route vocabulary; one `POST /api/model-binding` on Save, sheet closes only on success |
| `web/shell/config.js` | The configuration sheet: everything the reader writes rather than reads, opened from the gear in the header. It holds the model binding half, the session settings that are not a model's (the sandbox, the forbidden patterns, the approval list) and the tool list. It is a `<dialog>`, so the focus trap and Escape come from the browser |
| `web/input/composer.js` | The composer and everything it starts: the press's mark (an arrow while a turn is the thing the press would start, a square while one is running and the press would end it), the field growing to its own text, the one place a turn is sent from, and the edit flow — `beginEdit`, `cancelEdit`, `setComposerMode`, `sendEdit` — since an edit is a send whose text is a step back |
| `web/app.js` | The element lookups and the start-up order, and nothing else |

A transcript block and its element are separate things: the block is plain data (`id`, `kind`, `text`, `children`, `collapsed`, …) and the element is a custom element that draws itself from it on connect. `sync(block)` is the only way in, so a patch and a first paint take the same path, and the coalesced re-render in `web/stream/transcript.js` only has to decide *which* blocks bear re-reading rather than how to draw them.

**One button, one mark.** The send control is an SVG arrow in a filled accent circle at the field's lower right; while a turn runs it becomes a solid square meaning the same press stops that turn. It keeps `aria-label` (`Send`, `Stop`, `Stopping`) and `title`. `renderSendButton` is the only writer, toggling the `hidden` attribute rather than the property (SVG `hidden` is UA-styled, so assigning `false` leaves the mark visible), and disables the button from the press until `done` so `cancel` cannot be sent twice.

Re-rendering is deferred to the next animation frame (one paint per fast stream), so a pending frame is owed:

- **Anything that stops the bubble being the live one draws first.** `done` can share a tick with the last chunk, so `finishAssistantMessage()` flushes; paths discarding the bubble (`removeCurrentAssistantMessage`, error frame, server switch) cancel the pending frame instead.
- **A hidden tab is not painted**, so `visibilitychange` flushes on hide to keep the DOM current at the moment painting stops.

The block list is a timeline in the order the turn happened. Reasoning is one sibling block per provider reasoning block, neither merged nor split; tool calls are peers of reasoning and text, not children. `web/stream/transcript.js` builds this shape from the event stream and `web/blocks/history.js` rebuilds the same order from stored `output_blocks`, with a replayed tool card preferring its block's own `status` (`pending`, `completed`, `interrupted`). Blocks are reconciled by id. A block is open while streaming and folds as soon as it ends, including in replayed history, and never groups behind a summary. `collapsible` marks a folding block; `block-node.js` builds and re-reads its header, body and arrow.

Auto-follow asks `isAtBottom()` on each use, read *before* appending, since content grows without a scroll event and a stored scroll flag goes stale on append. Scrolling up suspends following; returning to the bottom resumes it.

**A model is a form, not a menu.** Product (where) and model (how: sampling, reasoning, cap, window) are edited together. Both menus come from `/api/products` and the account catalogue; the model menu adds agent-listed names, puts the current name first if the catalogue fails, and yields to a prefilled text box only for a genuinely empty catalogue (`"agents":null,"models":null`), with `#md-error` distinguishing that from a failed read. The two controls are never both shown. An empty address means the product default (`null` on save); clearing `temperature` restores the default; `auto` writes no reasoning key; a refusal such as `'top_p' must be above 0 and at most 1` keeps the sheet open with the reason in `#md-error`. Saving writes the file *and* clears `temperature`, `max_tokens` and reasoning session overrides, which outrank the file. Changing the product menu rewrites the address box from `/api/products`; a typed value is kept otherwise. Save takes `Saving…`, `disabled` and `aria-busy="true"` while the product catalogue check and `POST /api/model-binding` run, guarded against a second press. Styling is on `dialog` by element; `✕` is the only drawn exit besides Escape/backdrop, and there is no `Agent` row because a process serves one agent.

## How the page is served

The UI travels with the binary, not with the workspace the session is pointed at, so `GetWebDir` resolves the page directory in this order and takes the first that exists:

| Order | Candidate | Why |
| :---- | :-------- | :-- |
| 1 | `$PU_WEB_DIR` | The one explicit override, for a checkout whose layout we cannot guess |
| 2 | `<executable>/web` | A page placed beside the executable, for a local or build-tree layout |
| 3 | `<executable>/../share/pu/web` | Install prefix beside `/usr/bin` or `/usr/local/bin` |
| 4 | `./web` | Last resort: current working directory |

Only files in that directory are served (directories and missing targets get `404`), so a new `web/*.js` needs no server change. The target is joined with `operator/` after dropping the leading slash and mapping `/` to `index.html`. On macOS `_NSGetExecutablePath` may leave `..`, so the path is resolved before taking its directory.
