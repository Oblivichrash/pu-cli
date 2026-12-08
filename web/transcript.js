// SPDX-License-Identifier: GPL-3.0-only

"use strict";

let assistantRenderFrame = null;
let pendingScrollFollow = false;
let renderedBlockNodes = new Map();

function startAssistantMessage() {
  PU.currentAssistantBlocks = [];
  PU.currentAssistantEl = createMessage("assistant", PU.currentAssistantBlocks);
  PU.currentAssistantEl.classList.add("typing");
  renderedBlockNodes = new Map();
}

function finishAssistantMessage() {
  flushAssistantRender();
  if (!PU.currentAssistantEl) return;
  PU.currentAssistantEl.classList.remove("typing");
  PU.currentAssistantEl = null;
  PU.currentAssistantBlocks = [];
  renderedBlockNodes = new Map();
}

function removeCurrentAssistantMessage() {
  discardAssistantRender();
  if (!PU.currentAssistantEl) return;
  PU.currentAssistantEl.remove();
  PU.currentAssistantEl = null;
  PU.currentAssistantBlocks = [];
  renderedBlockNodes = new Map();
}

function applyCurrentFrame(type, payload) {
  if (!PU.currentAssistantEl) return;
  applyBlockFrame(PU.currentAssistantBlocks, type, payload);
  updateCurrentAssistantBlocks();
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

function syncBlockTree(blocks, container) {
  const wanted = new Set();
  blocks.forEach((block, index) => {
    if (!block.id) block.id = newBlockId(block.kind || block.type || BLOCK_TYPES.TEXT);
    wanted.add(block.id);
    let node = renderedBlockNodes.get(block.id);
    if (!node) {
      node = createBlockNode(block);
      renderedBlockNodes.set(block.id, node);
    } else {
      node.sync(block);
    }
    if (container.childNodes[index] !== node) container.insertBefore(node, container.childNodes[index] || null);
  });
  for (const [id, node] of renderedBlockNodes) {
    if (!wanted.has(id) && node.isConnected) node.remove();
  }
  while (container.childNodes.length > blocks.length) container.removeChild(container.lastChild);
}

function renderAssistantBlocks(stickToBottom) {
  if (!PU.currentAssistantEl) return;
  const container = PU.currentAssistantEl.querySelector(".blocks-container");
  if (!container) return;
  const follow = stickToBottom !== false && isAtBottom();
  syncBlockTree(PU.currentAssistantBlocks, container);
  if (follow) scrollToBottom();
}

function handleBlockStart(payload) {
  applyCurrentFrame("block_start", payload);
}

function handleBlockDelta(payload) {
  applyCurrentFrame("block_delta", payload);
}

function handleBlockEnd(payload) {
  applyCurrentFrame("block_end", payload);
}

function handleToolStart(payload) {
  applyCurrentFrame("tool_start", payload);
}

function handleToolEnd(payload) {
  applyCurrentFrame("tool_end", payload);
}

function handleTurnSnapshot(payload) {
  if (!payload || payload.finished) return;
  const blocks = blocksFromSnapshot(payload);
  if (!PU.currentAssistantEl) {
    if (blocks.length === 0) return;
    PU.currentAssistantBlocks = [];
    PU.currentAssistantEl = createMessage("assistant", PU.currentAssistantBlocks);
    PU.currentAssistantEl.classList.add("typing");
    renderedBlockNodes = new Map();
  }
  PU.currentAssistantBlocks = blocks;
  renderedBlockNodes = new Map();
  updateCurrentAssistantBlocks();
}
