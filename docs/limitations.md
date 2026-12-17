# Known Limitations

What this build does not do, or does deliberately in a way a reader would otherwise read as a bug. Each entry states the limit and why it was chosen, because a limit with no reason beside it is the first thing someone "fixes" back into the defect it was written around.

## What no test catches

- **The browser modules are not executed by any test.** `ctest` checks the source rules — every script in the tree has a tag, the tags resolve, the order keeps `app.js` last, relative links in documents resolve — but this repository has no JavaScript runtime in its toolchain, so a change is not parsed or run by the suite. What is covered underneath is the contract: a serve-stack test asserts the `page` envelope a replayed turn receives. What is not is a syntax error, a renamed function or a wrong DOM selector reaching a browser. The field names a module reads can be traced to their writer in `src/`, which is what caught the mismatches so far, but a reader doing that trace is the gate above source-level rules.
- **Nothing checks that the C library symbols in a static archive are unique.** Two translation units in `pu_llm` defined `ProductName`, `ParseProductId` and four others identically. GNU ld resolves that silently; MSVC reports `LNK2005` and links nothing. The local gate could not have seen it, and until CI ran on Windows nothing did.

## Routes and attachments

- **A product's listed routes are not yet a capability gate.** `model::EffectiveRoute` can assemble a route for a protocol the product did not list, so configuration is not refused when it names a combination the upstream does not currently serve. Tencent may gain more protocols, and the support matrix will be tightened separately.
- **The Anthropic attachment shape is reserved but not built.** The route advertises image and document blocks to the page, while the current projection refuses an attachment before it reaches the provider. Other routes carry images; no route currently sends a file.

## What a turn does that a reader may not expect

- **A turn ends when the model stops calling tools.** There is no per-turn cap on how many calls it may make, and nothing tells it that one exists: the loop runs until a reply carries no tool call, or until the caller interrupts it.

## What is kept, and how long

- **A cursor does not outlive its buffer.** The pager keeps the last 8 buffers within 4 MiB; a page for one already dropped is refused rather than answered from another command's output, so the model runs the command again. A cursor names its own run, so the other half of that risk does not exist: a page request cannot reach a different command's output and does not have to restate the command to prove it. [paging.md](paging.md) owns the shapes.
- **The store is only persisted after a completed interaction and on shutdown.** A crash loses everything since the last save, and the store is held in memory in between.
- **An attachment is not in the session file.** A message stores the id of a payload, and the payload lives in the pager: 20 MiB across all of them, 5 MiB for any one, both configurable. Reopening a session whose picture has been evicted leaves a block that names nothing, and the turn that would send it is refused rather than sent without it — attaching the file again is the recovery. This is deliberate: a transcript with a picture folded into it stops being a description of the conversation.

## Delegation

The three entries below are all consequences of one decision: a delegated turn is a second `Runtime` reading its own directory's `agents.json`, not a continuation of the caller's. [runtime.md](runtime.md#delegation) owns the mechanics.

- **A delegated turn cannot be asked for approval, and cannot be sandboxed tighter than its own file says.** The child `Runtime` never calls `EnableApprovalGate()`, so a tool call its directory's `approval_patterns` cover comes back `kNobodyToAsk` even when a user is sitting in front of the page: the approval channel belongs to the parent's toolbox, not the child's. And the parent's sandbox does not reach into the child at all — `Inside()` guards the `ask` string, not the work that follows it, so a directory you delegate to is trusted as far as its own `agents.json` allows. Both are deliberate: a child that inherited the parent's policy would turn that file into a suggestion instead of the boundary.
- **A delegated directory's table is a conversation artifact, not a reviewed one.** In the intended use the calling model writes `.pu/agents.json` into the child directory and then asks it, so the child's system prompt, tools, model and sandbox are the caller's text. That is deliberately allowed — it is how a purpose-built expert is created mid-turn — but the child's file then carries no more trust than the turn that wrote it: configuration for one conversation, not a policy anyone reviewed.
- **An absolute path reaches a directory outside this workspace's tree.** A relative `ask` in `ask_dir` stays under the workspace; an absolute one is taken as-is, and the target's own `delegation: "open"` is the only gate. A model that can name a path can therefore reach any workspace on the machine that accepts delegation, with that workspace's own sandbox and tools. Do not set `delegation: "open"` on a workspace you would not let any caller ask.
- **A stopped or overlong delegated turn is reported, not resumed.** Its answer is dropped, and the asking model reads a note saying so; the work the child did is still in the child's own turn, which the parent never sees.

## Platform

- **On Windows a silent command cannot be stopped.** `exec::Run`'s Windows reader is a blocking `popen` read and notices the stop token only between two reads, so a command that prints nothing runs to its own end there. The POSIX reader waits in `poll` and kills the process group, which stops the same command on Linux and macOS.
- **Environment probing can come up empty.** An absent `uname` on POSIX yields nothing, and a failed Windows kernel API falls back to `"unknown"`.
