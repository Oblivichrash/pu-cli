// SPDX-License-Identifier: GPL-3.0-only

"use strict";

function parseToolArguments(raw) {
  if (typeof raw === "string") {
    try {
      return JSON.parse(raw);
    } catch (_) {
      return raw;
    }
  }
  return raw === undefined ? null : raw;
}

function toolStatus(status) {
  if (status === "completed" || status === "done") return "done";
  if (status === "interrupted" || status === "pending") return status;
  return "done";
}

// Rebuild the stored assistant turn in the order the provider emitted it.
// Reasoning, text and tool calls are peers; no tool is a child of a thinking
// block because the model did not emit it that way.
function stepsFromMessage(msg) {
  const steps = [];
  const blocks = Array.isArray(msg.output_blocks) ? msg.output_blocks : [];
  for (const block of blocks) {
    if (!block) continue;
    if (block.kind === BLOCK_TYPES.REASONING && typeof block.text === "string" && block.text) {
      steps.push(reasoningBlock(block.text));
    } else if (block.kind === BLOCK_TYPES.TEXT && typeof block.text === "string" && block.text) {
      steps.push(textBlock(block.text));
    } else if (block.kind === BLOCK_TYPES.TOOL) {
      steps.push(toolCallBlock(block.tool || {}, toolStatus(block.status)));
    }
  }
  return steps;
}

function toolCallBlock(call, status) {
  const fn = call.function || call;
  return {
    id: call.id || newBlockId(BLOCK_TYPES.TOOL),
    kind: BLOCK_TYPES.TOOL,
    tool_name: fn.name || "unknown",
    args: parseToolArguments(fn.arguments),
    output: "",
    error: "",
    children: [],
    status,
    streaming: false,
    collapsed: status === "done",
  };
}

function reasoningBlock(text) {
  return {
    id: newBlockId(BLOCK_TYPES.REASONING),
    kind: BLOCK_TYPES.REASONING,
    text,
    children: [],
    status: "done",
    streaming: false,
    collapsed: true,
  };
}

function textBlock(text) {
  return {
    id: newBlockId(BLOCK_TYPES.TEXT),
    kind: BLOCK_TYPES.TEXT,
    text,
    children: [],
    status: "done",
    streaming: false,
    collapsed: false,
  };
}

function applyToolResult(blocks, msg) {
  const block = findBlock(blocks, msg.tool_call_id);
  if (!block || block.kind !== BLOCK_TYPES.TOOL) return;
  block.output = typeof msg.output === "string" ? msg.output : (msg.content || "");
  block.error = msg.error || "";
  if (msg.page) block.page = msg.page;
  block.status = "done";
  block.collapsed = true;
}

function groupHistory(history) {
  const turns = [];
  let reply = null;

  const closeReply = () => {
    if (reply) turns.push(reply);
    reply = null;
  };
  const currentReply = () => {
    if (!reply) reply = { role: "assistant", blocks: [] };
    return reply;
  };

  for (const msg of history) {
    const content = msg.content || "";

    if (msg.role === "system") {
      closeReply();
      turns.push({ role: "system", text: content });
    } else if (msg.role === "user") {
      closeReply();
      turns.push({ role: "user", text: content, turn: msg.id, attachments: msg.attachments });
    } else if (msg.role === "tool") {
      applyToolResult(currentReply().blocks, msg);
    } else if (msg.role === "assistant") {
      const bubble = currentReply();
      const fromStore = blockFromHistory(msg);
      if (fromStore) {
        bubble.blocks.push(fromStore);
      } else {
        for (const step of stepsFromMessage(msg)) {
          if (!ACTIVITY_KINDS.has(step.kind)) {
            bubble.blocks.push(step);
            continue;
          }
          const last = bubble.blocks[bubble.blocks.length - 1];
          if (last && last.kind === BLOCK_TYPES.ACTIVITY) {
            last.children.push(step);
            last.status = step.status === "interrupted" ? "interrupted" : last.status;
          } else {
            bubble.blocks.push(newActivityBlock([step], true, false));
          }
        }
      }
      if (msg.usage) bubble.usage = msg.usage;
    }
  }

  closeReply();
  return turns;
}
