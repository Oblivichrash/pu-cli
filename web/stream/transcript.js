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
  groupActivityBlocks(PU.currentAssistantBlocks, true);
  finishBlockTree(PU.currentAssistantBlocks);
  flushAssistantRender();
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
  groupActivityBlocks(PU.currentAssistantBlocks, false);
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
  blocks.forEach((block) => {
    if (!block.id) block.id = newBlockId(block.kind || BLOCK_TYPES.TEXT);
  });
  syncKeyedChildren(blocks, container, renderedBlockNodes);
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
  groupActivityBlocks(blocks, false);
  if (!PU.currentAssistantEl) {
    if (blocks.length === 0) return;
    PU.currentAssistantBlocks = [];
    PU.currentAssistantEl = createMessage("assistant", PU.currentAssistantBlocks);
    PU.currentAssistantEl.classList.add("typing");
    renderedBlockNodes = new Map();
  }
  // The nodes stay: block ids are stable across snapshots, so the keyed sync reuses them
  // instead of a rebuild that flickers and reopens what the reader folded.
  PU.currentAssistantBlocks = blocks;
  updateCurrentAssistantBlocks();
}
