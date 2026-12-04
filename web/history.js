// SPDX-License-Identifier: GPL-3.0-only
// Folds a stored turn back into the bubbles a reader saw, so a replayed transcript is
// not a different shape from a live one.

"use strict";

// A string that is not JSON is kept as it came, so one unreadable call hides no other.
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

// "running" is the stream's word and is never stored; the store holds answered, not
// answered yet, or interrupted before it could run.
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

// Parsed by the running turn; the raw content is what is left when it could not be.
function applyToolResult(blocks, msg) {
  const block = blocks.find(
      (b) => (b.type === BLOCK_TYPES.TOOL_CALL || b.type === BLOCK_TYPES.SUBTASK) &&
          b.id === msg.tool_call_id);
  if (!block) return;
  block.output = typeof msg.output === "string" ? msg.output : (msg.content || "");
  block.error = msg.error || "";
  // Carried through the replay so a reloaded turn draws its pages the way the live turn did.
  // Set only when there is a page to carry: the server omits the field for a call that never
  // paged (`serve_http_routes.cpp` writes it under `!parsed.page.is_null()`), and a replayed
  // block that always carried `page: null` would be a different shape from a live one.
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
      // What the turn carried is kept beside its words: a picture and a question are one
      // message, and drawing the question alone would make a reloaded turn look like it was
      // asked about nothing.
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

      // What this turn cost, beside it rather than inside it. The last assistant message of a
      // turn carries the turn's figure, so a later one replaces an earlier one rather than
      // adding to it.
      if (msg.usage) bubble.usage = msg.usage;
    }
  }

  closeReply();
  return turns;
}
