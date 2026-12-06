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

function callStatus(statuses, index) {
  const stored = statuses[index];
  if (stored === "pending" || stored === "interrupted") return stored;
  return "done";
}

function thinkingText(msg) {
  if (!Array.isArray(msg.reasoning) || msg.reasoning.length === 0) return null;
  return msg.reasoning.map((block) => block.text || "").join("");
}

function appendThinking(blocks, text) {
  const thinking = blockAtEnd(
      blocks,
      BLOCK_TYPES.THINKING,
      () => ({ type: BLOCK_TYPES.THINKING, content: "", collapsed: true }));
  thinking.content += text;
}

function toolCallBlock(call, status) {
  const fn = call.function || {};
  return {
    type: blockKindForTool(fn.name),
    id: call.id || "unknown",
    name: fn.name || "unknown",
    args: parseToolArguments(fn.arguments),
    output: "",
    error: "",
    status,
    collapsed: true,
  };
}

function applyToolResult(blocks, msg) {
  const block = blocks.find(
      (b) => (b.type === BLOCK_TYPES.TOOL_CALL || b.type === BLOCK_TYPES.SUBTASK) &&
          b.id === msg.tool_call_id);
  if (!block) return;
  block.output = typeof msg.output === "string" ? msg.output : (msg.content || "");
  block.error = msg.error || "";
  if (msg.page) block.page = msg.page;
  block.status = "done";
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
      const text = thinkingText(msg);
      if (text) appendThinking(bubble.blocks, text);

      const calls = Array.isArray(msg.tool_calls) ? msg.tool_calls : [];
      const statuses = Array.isArray(msg.tool_call_status) ? msg.tool_call_status : [];
      calls.forEach((call, index) => {
        bubble.blocks.push(toolCallBlock(call, callStatus(statuses, index)));
      });

      if (content) {
        blockAtEnd(bubble.blocks, BLOCK_TYPES.TEXT, () => ({ type: BLOCK_TYPES.TEXT, content: "" }))
            .content += content;
      }

      if (msg.usage) bubble.usage = msg.usage;
    }
  }

  closeReply();
  return turns;
}
