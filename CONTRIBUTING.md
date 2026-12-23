# Contributing

## Scope

These rules apply to new work: every commit, pull request, and file added from here on. History is not rewritten to match them — an earlier commit that does not comply is left as it is.

The project is pre-1.0 and does not keep old configuration, file or API names for compatibility. A contract change replaces the old form and updates its code, tests and documentation together.

A change also removes what it leaves behind: a symbol, a file, a configuration key or a term that nothing uses anymore goes with it, and a test that pins a removed behavior is deleted rather than rewritten to accept the new one.

## Design
- Prefer a coherent refactor over a compatibility layer: a new shape replaces the old one instead of wrapping it.
- Remove dead symbols, stale terminology and orphan tests with the change that makes them dead.
- A security boundary that is off by default is not a boundary. [docs/security.md](docs/security.md) owns the trust boundary and what may be enabled by default.

## Pull Requests
- Title: the same Conventional Commits form as a commit subject.
- Fill in every section of the [template](.github/pull_request_template.md).
- A `Co-authored-by:` trailer is a record of a real co-author, never a requirement: no trailer is expected on a change you wrote alone.

Work happens on a branch taken from `develop` and lands through a pull request merged into `develop`. `develop` is cut from `main` and merges back into `main` through a pull request; `main` is the line a release builds from. Merge with a merge commit or a squash, never a rebase: a rebase rewrites commits that another line may already name as ancestors, so a second branch only drifts — and rebase-merged, it drifts silently.

## Commit Messages
Follow [Conventional Commits](https://www.conventionalcommits.org/): one coherent change per commit, an imperative summary within 72 characters, and a body that says why.

- Bullet points are the default shape of the body: each starts with a capital letter and ends without a period. A short paragraph is equally acceptable where a list would read as fragments — a fix that needs one sentence of context is one sentence, not a list of one.
- Reason, trade-offs and history belong in the body. Design rationale that outlives the change belongs in `docs/`.
- A change that cannot be justified in this form is usually more than one commit.

```
<type>: <imperative summary>

- <change>
- <change>
```

## Code Style
- SPDX license header on every `.cpp` and `.hpp` file (`// SPDX-License-Identifier: GPL-3.0-only`). Generated or third-party files are exempt.
- Match the surrounding code: indentation, brace placement, include order and line width are what the file you are editing already does. Nothing checks formatting, so a tree that drifts is a change to review like any other rather than a failed build.
- A comment explains why the code is the way it is: an external protocol fact, a platform `#ifdef` behavior, or an invariant no signature expresses. It does not restate what the next line does, and no commented-out code is kept.
- Compiled C++ source stays ASCII. Web files may use UTF-8.
- A public header may carry a short doc comment on a class or function whose contract is not obvious from its name. A link to the document that owns a rule — `// see docs/providers.md` — is welcome where it saves the reader a search; a comment that paraphrases the document is not.
- A comment describes what holds now. What an earlier build did belongs to the commit that changed it, not to the line that replaced it.

## Testing
A change that alters behavior under `src/` needs a test in `tests/unit/` that fails without it. Documentation-only changes do not. A change is complete only after a warning-free build and the full `ctest` suite pass.

- One file per behavior domain: `tests/unit/test_<subject>.cpp`, where the subject is the module under test for most files and the area for the ones that span several (`test_serve_api.cpp`, `test_toolbox.cpp`, `test_cli_help.cpp`). A change to an existing area adds cases to the file that is already there rather than starting a second one; a new area gets a new file. Every file is listed in `tests/CMakeLists.txt`.
- Register cases with Catch2's `TEST_CASE`. By default CTest runs the suite in four parallel shards in lexical order, with a separate temporary directory for each shard. Configure with `-DPU_TEST_DISCOVER_CASES=ON` when a per-case test list is needed: discovery registers every case with `ctest`, so a case that compiles is a case that runs. A tag is optional and is reserved for a case that is expensive or talks to a real endpoint — `[probe]`, `[list_models]` — so it can be excluded with `--exclude` on a machine that has neither. A test of ordinary logic needs no tag.
- A test names the behavior it pins, not the function it calls: "a cancelled job cannot be moved again" rather than "test Update". The name is what a failure prints, and a reader who has never opened the file has to act on it.

## Where Things Live

Each fact has one home — link to it instead of copying it. When a change alters one of these, update the document in the same commit:

| What changes | Document that owns it |
|--------------|-----------------------|
| Rules (this file) | `CONTRIBUTING.md` |
| Commands and installed tools | `docs/commands.md` |
| Build, first run, and which document to read first | `README.md` |
| `agents.json`, environment variables, logging | `docs/configuration.md` |
| Web UI and API: WebSocket messages, REST endpoints | `docs/web/api.md` |
| The browser modules, and how the page is served | `docs/web/ui.md` |
| Layer boundaries, the dependency stack, the CMake targets | `docs/layout.md` |
| One `Runtime`: lifecycle, cancellation, streaming, the handler contract | `docs/runtime.md` |
| Delegation mechanics (second Runtime, one hop, token across boundary) | `docs/runtime.md#delegation` |
| Responses API remote-state contract (`previous_response_id`) | `docs/runtime.md#responses-api-remote-state` |
| Paged tool output: buffers, cursors, and what one call returns | `docs/paging.md` |
| Exit statuses, the exception hierarchy, and where a catch is allowed | `docs/errors.md` |
| Known limitations: what is absent, and which of it is by design | `docs/limitations.md` |
| Delegation consequences (no approval in child, child sovereignty, absolute path) | `docs/limitations.md#delegation` |
| The trust boundary, loopback-only routes, sandbox and approval patterns | `docs/security.md` |
| What an endpoint puts on the wire | `docs/providers.md` |
| An external system's contract, or a design considered before code | `docs/design/` |
| WorkBuddy upstream contract and migration target | `docs/design/workbuddy-upstream.md` |
| Canonical reasoning effort and its ownership | `docs/design/reasoning-effort.md` |
| Observed native reasoning vocabularies | `docs/design/reasoning-effort-fieldnotes.md` |
| Sampling keys a model fixes at runtime | `docs/design/sampling-refusal.md` |
| Direction for multi-agent serving, isolation and OIDC | `docs/design/multi-agent.md` |
| Model names, configuration keys, and catalogue metadata | `docs/design/model-capabilities.md` |
| Hosted NVIDIA routes and the candidate NIM deployment services | `docs/design/nvidia-nim-upstream.md` |
| Probed NVIDIA and NIM endpoint observations | `docs/design/nvidia-nim-fieldnotes.md` |

A document in `docs/design/` records what an outside system answers; the code that follows from it belongs to the files above. A stale document is a bug. Every user-visible behavior change updates the document that owns it in the same change. The commit and pull request carry the rationale and the migration note.

Conventions:

- Probed findings that are expected to drift — which fields a product honors, which model ids answer — go in a `*-fieldnotes.md` beside the contract and say plainly that they are observations rather than requirements. That is what keeps the contract document able to be stale-proof.
- Adding a file to `docs/` means adding a row to the table above in the same commit, so a new fact has exactly one home from the day it is written.

## Releases

### Where the version lives

`project(pu-cli VERSION x.y.z)` in [CMakeLists.txt](CMakeLists.txt) is the only copy. No source file, README or document restates it, so there is no second place to forget.

### When a version is cut

A release is a commit that:

1. sets `VERSION` in `CMakeLists.txt` to the release version,
2. tags the commit `vx.y.z`,
3. publishes a GitHub Release whose notes summarize the user-visible changes since the previous tag.

The commit and pull request are the detailed history. Release notes are written once, when the tag is published, from the merged pull requests; the repository does not carry a second running release log.
