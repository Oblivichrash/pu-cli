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

function callStatus(statuses, index) {
  return toolStatus(statuses[index]);
}

function reasoningText(msg) {
  if (!Array.isArray(msg.reasoning) || msg.reasoning.length === 0) return [];
  return msg.reasoning
      .filter((block) => block && typeof block.text === "string" && block.text)
      .map((block) => block.text);
}

// Rebuild the stored assistant turn in the order the provider emitted it.
// Reasoning, text and tool calls are peers; no tool is a child of a thinking
// block because the model did not emit it that way.
function stepsFromMessage(msg) {
  const calls = Array.isArray(msg.tool_calls) ? msg.tool_calls : [];
  const statuses = Array.isArray(msg.tool_call_status) ? msg.tool_call_status : [];
  const toolBlocks = calls.map((call, index) =>
      toolCallBlock(call, callStatus(statuses, index)));

  if (Array.isArray(msg.output_blocks) && msg.output_blocks.length > 0) {
    const steps = [];
    let toolIndex = 0;
    for (const block of msg.output_blocks) {
      if (!block) continue;
      if (block.kind === "reasoning" && typeof block.text === "string" && block.text) {
        steps.push(reasoningBlock(block.text));
      } else if (block.kind === "text" && typeof block.text === "string" && block.text) {
        steps.push(textBlock(block.text));
      } else if (block.kind === "tool") {
        const call = block.tool || {};
        steps.push(toolCallBlock(call, toolStatus(block.status)));
        toolIndex += 1;
      }
    }
    for (; toolIndex < toolBlocks.length; toolIndex += 1) steps.push(toolBlocks[toolIndex]);
    return steps;
  }

  // Fallback for older sessions without an ordered output sequence.
  const steps = [];
  for (const text of reasoningText(msg)) steps.push(reasoningBlock(text));
  for (const tool of toolBlocks) steps.push(tool);
  const content = msg.content || "";
  if (content) steps.push(textBlock(content));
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
        const steps = stepsFromMessage(msg);
        if (steps.length === 1) {
          bubble.blocks.push(steps[0]);
        } else if (steps.length > 1) {
          bubble.blocks.push({
            id: newBlockId(BLOCK_TYPES.GROUP),
            kind: BLOCK_TYPES.GROUP,
            children: steps,
            status: "done",
            streaming: false,
          });
        }
      }
      if (msg.usage) bubble.usage = msg.usage;
    }
  }

  closeReply();
  return turns;
}
