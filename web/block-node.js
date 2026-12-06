// SPDX-License-Identifier: GPL-3.0-only

"use strict";

const BLOCK_NODES = {
  [BLOCK_TYPES.THINKING]: ThinkingBlock,
  [BLOCK_TYPES.TOOL_CALL]: ToolBlock,
  [BLOCK_TYPES.SUBTASK]: SubtaskBlock,
  [BLOCK_TYPES.TEXT]: TextBlock,
};

function createBlockNode(block) {
  const Node = BLOCK_NODES[block.type];
  if (!Node) return null;
  const node = new Node();
  node._block = block;
  return node;
}

function toggleBlock(headerEl) {
  const wrapper = headerEl.parentElement;
  if (wrapper && wrapper.collapsible) wrapper.toggle();
}

function buildCollapsible(wrapper, header) {
  header.className = "block-header";
  header.onclick = () => toggleBlock(header);

  const icon = document.createElement("span");
  icon.className = "toggle-icon";
  header.appendChild(icon);

  const body = document.createElement("div");
  body.className = "block-body";

  wrapper.append(header, body);
  wrapper.body = body;
  wrapper.iconEl = icon;
  wrapper.collapsible = true;
}

function syncCollapsible(wrapper, block) {
  wrapper.body.classList.toggle("collapsed", !!block.collapsed);
  wrapper.iconEl.textContent = block.collapsed ? "▶" : "▼";
}

function toggleSelf(wrapper) {
  wrapper._block.collapsed = !wrapper._block.collapsed;
  syncCollapsible(wrapper, wrapper._block);
}

function blockStatusText(block) {
  if (block.status === "running") return "running…";
  if (block.status === "pending") return "no result";
  if (block.status === "interrupted") return "interrupted";
  return block.error ? "failed" : "";
}

const ONE_LINE_MAX = 60;

function oneLine(text, max = ONE_LINE_MAX) {
  const flat = String(text ?? "").replace(/\s+/g, " ").trim();
  return flat.length > max ? flat.slice(0, max) + "…" : flat;
}

function labelledPre(wrapperClass, label, text, preClass) {
  const wrapper = document.createElement("div");
  wrapper.className = wrapperClass;
  const strong = document.createElement("strong");
  strong.textContent = label;
  const pre = document.createElement("pre");
  if (preClass) pre.className = preClass;
  pre.textContent = text;
  wrapper.append(strong, pre);
  return wrapper;
}

function blockAtEnd(blocks, type, make) {
  const last = blocks[blocks.length - 1];
  if (last && last.type === type) return last;
  const block = make();
  blocks.push(block);
  return block;
}
