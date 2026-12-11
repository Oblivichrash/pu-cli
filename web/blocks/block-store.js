// SPDX-License-Identifier: GPL-3.0-only

"use strict";

let blockSequence = 0;

function newBlockId(kind) {
  blockSequence += 1;
  return `${kind}-${Date.now().toString(36)}-${blockSequence}`;
}

function findBlock(blocks, id) {
  for (const block of blocks || []) {
    if (block.id === id) return block;
    const found = findBlock(block.children, id);
    if (found) return found;
  }
  return null;
}

function newActivityBlock(children, collapsed, streaming) {
  return {
    id: newBlockId(BLOCK_TYPES.ACTIVITY),
    kind: BLOCK_TYPES.ACTIVITY,
    children,
    status: children.some((child) => child && child.status === "interrupted") ? "interrupted" : "done",
    streaming: Boolean(streaming),
    collapsed: Boolean(collapsed),
  };
}

function activityIdFor(block) {
  if (!block.id) block.id = newBlockId(block.kind || BLOCK_TYPES.TEXT);
  return `${BLOCK_TYPES.ACTIVITY}-${block.id}`;
}

function activityIsStreaming(activity) {
  return (activity.children || []).some((child) =>
    child && (child.streaming || child.status === "running"));
}

function foldActivityChild(block) {
  if (block && COLLAPSIBLE_KINDS.has(block.kind)) block.collapsed = true;
}

function foldActivityChildren(activity) {
  for (const child of activity.children || []) foldActivityChild(child);
}

function groupActivityBlocks(blocks, collapse) {
  const grouped = [];
  let activity = null;
  for (const block of blocks || []) {
    if (!block) {
      activity = null;
      grouped.push(block);
      continue;
    }
    if (block.kind === BLOCK_TYPES.ACTIVITY) {
      activity = block;
      grouped.push(block);
      continue;
    }
    if (!ACTIVITY_KINDS.has(block.kind)) {
      activity = null;
      grouped.push(block);
      continue;
    }
    if (!activity) {
      activity = newActivityBlock([], false, false);
      activity.id = activityIdFor(block);
      grouped.push(activity);
    }
    activity.children.push(block);
    if (collapse) foldActivityChild(block);
    if (block.status === "interrupted") activity.status = "interrupted";
  }
  for (const block of grouped) {
    if (!block || block.kind !== BLOCK_TYPES.ACTIVITY) continue;
    block.streaming = activityIsStreaming(block);
    if (collapse) {
      foldActivityChildren(block);
      block.collapsed = true;
    } else if (block.streaming) {
      block.collapsed = false;
    }
  }
  blocks.splice(0, blocks.length, ...grouped);
  return blocks;
}

function applyBlockFrame(blocks, type, payload) {
  const body = payload || {};
  if (type === "block_start") {
    const kind = body.kind || BLOCK_TYPES.TEXT;
    blocks.push({
      id: body.id || newBlockId(kind),
      kind,
      text: "",
      children: [],
      status: "running",
      streaming: true,
      collapsed: false,
    });
    return;
  }

  if (type === "block_delta") {
    const block = findBlock(blocks, body.id);
    if (block) block.text = String(block.text || "") + String(body.text || "");
    return;
  }

  if (type === "block_end") {
    const block = findBlock(blocks, body.id);
    if (block) {
      block.streaming = false;
      block.status = "done";
      // A finished reasoning block folds at once, as the server's snapshot state does; a
      // tool block folds at tool_end, and text does not fold.
      if (block.kind === BLOCK_TYPES.REASONING) block.collapsed = true;
    }
    return;
  }

  if (type === "tool_start") {
    blocks.push({
      id: body.id || newBlockId(BLOCK_TYPES.TOOL),
      kind: BLOCK_TYPES.TOOL,
      tool_name: body.name || "unknown",
      args: body.args ?? null,
      output: "",
      error: "",
      children: [],
      status: "running",
      streaming: false,
      collapsed: false,
    });
    return;
  }

  if (type === "tool_end") {
    let block = findBlock(blocks, body.id);
    if (!block) {
      blocks.push({
        id: body.id || newBlockId(BLOCK_TYPES.TOOL),
        kind: BLOCK_TYPES.TOOL,
        tool_name: body.name || "unknown",
        args: body.args ?? null,
        children: [],
      });
      block = findBlock(blocks, body.id);
    }
    if (!block) return;
    block.tool_name = block.tool_name || body.name || "unknown";
    block.args = block.args ?? body.args ?? null;
    block.output = String(body.output || "");
    block.error = String(body.error || "");
    if (body.duration_ms !== undefined) block.duration_ms = body.duration_ms;
    if (body.page !== undefined) block.page = body.page;
    block.status = "done";
    block.collapsed = true;
  }
}

function finishBlockTree(blocks) {
  for (const block of blocks || []) {
    block.streaming = false;
    if (block.status === "running") block.status = "done";
    if (COLLAPSIBLE_KINDS.has(block.kind)) block.collapsed = true;
    finishBlockTree(block.children);
  }
}

function blocksFromSnapshot(snapshot) {
  const blocks = Array.isArray(snapshot && snapshot.blocks) ? snapshot.blocks : [];
  const copy = JSON.parse(JSON.stringify(blocks));
  if (snapshot && snapshot.finished) finishBlockTree(copy);
  return copy;
}

function coerceBlock(value) {
  if (!value || typeof value !== "object") return null;
  const kind = value.kind || BLOCK_TYPES.TEXT;
  return {
    id: value.id || newBlockId(kind),
    kind,
    text: String(value.text || ""),
    children: (Array.isArray(value.children) ? value.children : []).map(coerceBlock).filter(Boolean),
    status: value.status || "done",
    streaming: false,
    collapsed: Boolean(value.collapsed),
    tool_name: value.tool_name || value.name,
    args: value.args,
    output: value.output,
    error: value.error,
    duration_ms: value.duration_ms,
    page: value.page,
  };
}

function blockFromHistory(message) {
  if (!message || typeof message !== "object") return null;
  if (message.block && typeof message.block === "object") return coerceBlock(message.block);
  if (message.kind || message.children) return coerceBlock(message);
  return null;
}
