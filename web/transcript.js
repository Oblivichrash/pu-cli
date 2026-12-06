// SPDX-License-Identifier: GPL-3.0-only

"use strict";

let assistantRenderFrame = null;
let pendingScrollFollow = false;

function startAssistantMessage() {
  PU.currentAssistantBlocks = [];
  PU.currentAssistantEl = createMessage("assistant", PU.currentAssistantBlocks);
  PU.currentAssistantEl.classList.add("typing");
}

function finishAssistantMessage() {
  flushAssistantRender();
  if (!PU.currentAssistantEl) return;
  PU.currentAssistantEl.classList.remove("typing");
  PU.currentAssistantEl = null;
  PU.currentAssistantBlocks = [];
}

function removeCurrentAssistantMessage() {
  discardAssistantRender();
  if (!PU.currentAssistantEl) return;
  PU.currentAssistantEl.remove();
  PU.currentAssistantEl = null;
  PU.currentAssistantBlocks = [];
}

function pushBlock(block) {
  PU.currentAssistantBlocks.push(block);
  updateCurrentAssistantBlocks();
  return block;
}

function updateCurrentAssistantBlocks(stickToBottom) {
  if (stickToBottom !== false) pendingScrollFollow = true;
  if (assistantRenderFrame !== null) return;
  assistantRenderFrame = requestAnimationFrame(() => {
    assistantRenderFrame = null;
    const follow = pendingScrollFollow;
    pendingScrollFollow = false;
    renderAssistantBlocks(follow);
  });
}

function flushAssistantRender() {
  if (assistantRenderFrame === null) return;
  cancelAnimationFrame(assistantRenderFrame);
  assistantRenderFrame = null;
  const follow = pendingScrollFollow;
  pendingScrollFollow = false;
  renderAssistantBlocks(follow);
}

function discardAssistantRender() {
  if (assistantRenderFrame === null) return;
  cancelAnimationFrame(assistantRenderFrame);
  assistantRenderFrame = null;
  pendingScrollFollow = false;
}

document.addEventListener("visibilitychange", () => {
  if (document.hidden) flushAssistantRender();
});

function syncBlockNode(block, container, index) {
  if (!block.node) block.node = createBlockNode(block);
  if (container.childNodes[index] !== block.node) {
    container.insertBefore(block.node, container.childNodes[index] || null);
  } else {
    block.node.sync(block);
  }
}

function renderAssistantBlocks(stickToBottom) {
  if (!PU.currentAssistantEl) return;
  const container = PU.currentAssistantEl.querySelector(".blocks-container");
  if (!container) return;

  const follow = stickToBottom !== false && isAtBottom();

  PU.currentAssistantBlocks.forEach((block, i) => syncBlockNode(block, container, i));

  while (container.childNodes.length > PU.currentAssistantBlocks.length) {
    container.removeChild(container.lastChild);
  }
  if (follow) scrollToBottom();
}

function handleToolStart(payload) {
  pushBlock({
    type: blockKindForTool(payload.name),
    id: payload.id,
    name: payload.name,
    args: payload.args,
    output: "",
    error: "",
    status: "running",
    collapsed: true,
  });
}

function handleToolEnd(payload) {
  const block = PU.currentAssistantBlocks.find(
      (b) => (b.type === BLOCK_TYPES.TOOL_CALL || b.type === BLOCK_TYPES.SUBTASK) &&
          b.id === payload.id);
  if (!block) {
    pushBlock({
      type: blockKindForTool(payload.name),
      id: payload.id,
      name: payload.name || "",
      args: payload.args ?? null,
      output: payload.output || "",
      error: payload.error || "",
      page: payload.page ?? null,
      status: "done",
      collapsed: true,
    });
    return;
  }
  block.output = payload.output || "";
  block.error = payload.error || "";
  block.page = payload.page ?? null;
  block.status = "done";
  updateCurrentAssistantBlocks();
}

function handleChunk(payload) {
  const block = blockAtEnd(
      PU.currentAssistantBlocks, BLOCK_TYPES.TEXT, () => ({ type: BLOCK_TYPES.TEXT, content: "" }));
  block.content += payload.text || "";
  updateCurrentAssistantBlocks();
}

function handleThinking(payload) {
  const text = payload.text || "";
  if (!text) return;
  const block = blockAtEnd(
      PU.currentAssistantBlocks,
      BLOCK_TYPES.THINKING,
      () => ({ type: BLOCK_TYPES.THINKING, content: "", collapsed: true }));
  block.content += text;
  updateCurrentAssistantBlocks();
}

function handleTurnSnapshot(payload) {
  if (!payload || payload.finished) return;
  const blocks = blocksFromSnapshot(payload);
  if (!PU.currentAssistantEl) {
    if (blocks.length === 0) return;
    PU.currentAssistantBlocks = [];
    PU.currentAssistantEl = createMessage("assistant", PU.currentAssistantBlocks);
    PU.currentAssistantEl.classList.add("typing");
  }
  PU.currentAssistantBlocks.length = 0;
  for (const block of blocks) PU.currentAssistantBlocks.push(block);
  updateCurrentAssistantBlocks();
}

function blocksFromSnapshot(snapshot) {
  const blocks = [];
  const thinking = snapshot.thinking || "";
  if (thinking) {
    blocks.push({ type: BLOCK_TYPES.THINKING, content: thinking, collapsed: true });
  }
  for (const tool of snapshot.tools || []) {
    const done = tool.state === "done";
    blocks.push({
      type: blockKindForTool(tool.name),
      id: tool.id,
      name: tool.name || "unknown",
      args: tool.args ?? null,
      output: done ? (tool.output || "") : "",
      error: done ? (tool.error || "") : "",
      page: done ? (tool.page ?? null) : null,
      status: done ? "done" : "running",
      collapsed: true,
    });
  }
  const text = snapshot.text || "";
  if (text) blocks.push({ type: BLOCK_TYPES.TEXT, content: text });
  return blocks;
}
