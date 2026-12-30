# Known Limitations

What this build does not do, or does deliberately in a way a reader would otherwise read as a bug. Each entry states the limit and why it was chosen, because a limit with no reason beside it is the first thing someone "fixes" back into the defect it was written around.

## What no test catches

- **The browser modules are not executed by any test.** `ctest` checks source rules (script tags, load order, relative links) and a serve-stack test asserts the replayed `page` envelope, but no JavaScript runtime parses or runs the page. Syntax errors, renamed functions and wrong DOM selectors are caught only by tracing field names to their writer in `src/` or by a browser.
- **Nothing checks that C library symbols in a static archive are unique.** GNU ld resolves duplicates silently; MSVC reports `LNK2005`, so Windows CI is the only gate.

## What a turn does that a reader may not expect

- **A turn ends when the model stops calling tools.** There is no per-turn cap on how many calls it may make, and nothing tells it that one exists: the loop runs until a reply carries no tool call, or until the caller interrupts it.

## What is kept, and how long

- **A cursor does not outlive its buffer.** The pager keeps the last `retain_buffers` buffers within `retain_bytes` ([`paging`](configuration.md#paging)); a page for a dropped buffer is refused rather than answered from another command's output. A cursor names its own run, so a page request cannot reach a different command's output. [paging.md](paging.md) owns the shapes.
- **The store is only persisted after a completed interaction and on shutdown.** A crash loses everything since the last save, and the store is held in memory in between.
- **An attachment is not in the session file.** A message stores the id of a payload, and the payload lives in the pager, bounded by `retain_payload_bytes` overall and the per-medium `max_*_bytes` under [`payloads`](configuration.md#payloads). Reopening a session whose picture has been evicted leaves a block that names nothing, and the turn that would send it is refused rather than sent without it — attaching the file again is the recovery. This is deliberate: a transcript with a picture folded into it stops being a description of the conversation.

## Delegation

The mechanics of a delegated turn live in [runtime.md](runtime.md#delegation); this section records the deliberate consequences of that decision.

- **A delegated turn has no approval gate and inherits no parent sandbox.** The child `Runtime` never calls `EnableApprovalGate()`, so a matching `approval_patterns` call returns `kNobodyToAsk` even with a user at the page; its own `agents.json` is the only policy. Inheriting the parent's policy would turn the child's file into a suggestion rather than a boundary.
- **A delegated directory's table is a conversation artifact, not a reviewed policy.** The calling model may write the child's `.pu/agents.json` mid-turn to create a purpose-built expert, so that file carries no more trust than the turn that wrote it.
- **An absolute `ask_dir` path reaches outside this workspace.** A relative `ask` stays under the workspace; an absolute one is gated only by the target's `delegation: "open"`, so it reaches any workspace on the machine that accepts delegation with that workspace's own sandbox and tools.
- **A stopped or overlong delegated turn is reported, not resumed.** Its answer is dropped, and the asking model reads a note saying so; the work the child did is still in the child's own turn, which the parent never sees.

## Platform

- **On Windows a silent command cannot be stopped.** `exec::Run`'s Windows reader is a blocking `popen` read and notices the stop token only between two reads, so a command that prints nothing runs to its own end there. The POSIX reader waits in `poll` and kills the process group, which stops the same command on Linux and macOS.
- **Environment probing can come up empty.** An absent `uname` on POSIX yields nothing, and a failed Windows kernel API falls back to `"unknown"`.
