# The Web UI

What the page `pu serve` hands out is built from, and how the files reach a browser. The socket protocol and the REST routes are in [api.md](api.md).

## Browser modules

Plain scripts, no build step: the load order in `web/index.html` *is* the dependency order and module entry points are globals. `web/core/state.js` owns the one mutable `PU` object; all other modules read and write `PU` directly. Directories are only a map — moving a file updates `web/index.html` while preserving order, and `tests/unit/test_project_rules.cpp` checks that every local script exists and that cross-module definitions load before their callers.

A transcript block and its element are separate things: the block is plain data (`id`, `kind`, `text`, `children`, `collapsed`) and the element is a custom element that draws itself from it on connect. `sync(block)` is the only way in, so a patch and a first paint take the same path. Blocks are reconciled by id, and a block is open while streaming and folds as soon as it ends, including in replayed history.

Reasoning is one sibling block per provider reasoning block, neither merged nor split; tool calls are peers of reasoning and text, not children.

**No local copy of a server fact.** `/api/session` carries the workspace name, `/api/products` the routes and their capabilities, `/api/catalogue` the models, `/api/capabilities` what the protocol in force can carry, and `/api/transcription` whether a dictation route is reachable. The page reads them and never keeps a table of its own.

**Saving a model binding writes the file and clears session overrides**, which outrank the file. Changing the product menu rewrites the address box from `/api/products`; a typed value is kept otherwise. Clearing `temperature` omits it; `auto` writes no reasoning key.

**Re-rendering is deferred to the next animation frame**, so a pending frame is owed: anything that stops the bubble being the live one draws first (`done` can share a tick with the last chunk, so `finishAssistantMessage()` flushes, and paths discarding the bubble cancel the pending frame instead), and a hidden tab is not painted, so `visibilitychange` flushes on hide to keep the DOM current at the moment painting stops. Auto-follow asks `isAtBottom()` on each use, read *before* appending, since content grows without a scroll event and a stored scroll flag goes stale on append.

**The composer records 16 kHz mono PCM and wraps it in WAV** before `POST /api/transcribe`: a browser's `MediaRecorder` container is not a dictation format on every server. The microphone appears only when `/api/transcription` reports `available`.

**A hidden attribute is not a property.** `renderSendButton` is the only writer and toggles the `hidden` attribute rather than the property (SVG `hidden` is UA-styled, so assigning `false` leaves the mark visible).

The look lives in `web/style.css` and is shared by the chat, the model page and the settings page: a page positions a component and never restyles one. Anything circular (avatars, icon buttons, the connection dot, the send disc) is a seal or a dot rather than a container, and is the one exception to the otherwise square-corner rule. Dark mode redefines the tokens, so a component needs no dark variant of its own.

## How the page is served

The UI travels with the binary, not with the workspace the session is pointed at, so `GetWebDir` resolves the page directory in this order and takes the first that exists:

| Order | Candidate | Why |
| :---- | :-------- | :-- |
| 1 | `$PU_WEB_DIR` | The one explicit override, for a checkout whose layout cannot be guessed |
| 2 | `<executable>/web` | A page placed beside the executable, for a local or build-tree layout |
| 3 | `<executable>/../share/pu/web` | Install prefix beside `/usr/bin` or `/usr/local/bin` |
| 4 | `./web` | Last resort: current working directory |

Only files in that directory are served (directories and missing targets get `404`), so a new `web/*.js` needs no server change. The target is joined with `operator/` after dropping the leading slash and mapping `/` to `index.html`. On macOS `_NSGetExecutablePath` may leave `..`, so the path is resolved before taking its directory.
