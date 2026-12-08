// SPDX-License-Identifier: GPL-3.0-only

"use strict";

class GroupBlock extends HTMLElement {
  connectedCallback() {
    if (this.dataset.built) return;
    this.dataset.built = "1";
    this.className = "block-group";
    if (this._block) this.sync(this._block);
  }

  sync(block) {
    this._block = block;
    const children = document.createElement("div");
    children.className = "block-children";
    syncBlockChildren(block, children);
    this.replaceChildren(children);
  }
}

const BLOCK_NODES = {
  [BLOCK_TYPES.GROUP]: GroupBlock,
  [BLOCK_TYPES.REASONING]: ReasoningBlock,
  [BLOCK_TYPES.TOOL]: ToolBlock,
  [BLOCK_TYPES.TEXT]: TextBlock,
};

function createBlockNode(block) {
  const Node = BLOCK_NODES[block.kind] || BLOCK_NODES[block.type];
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
  wrapper.body.classList.toggle("collapsed", Boolean(block.collapsed));
  wrapper.iconEl.textContent = block.collapsed ? "▶" : "▼";
}

function toggleSelf(wrapper) {
  wrapper._block.collapsed = !wrapper._block.collapsed;
  syncCollapsible(wrapper, wrapper._block);
}

function blockStatusText(block) {
  if (block.status === "running" || block.streaming) return "running…";
  if (block.status === "pending") return "no result";
  if (block.status === "interrupted") return "interrupted";
  if (block.error) return "failed";
  return "";
}

function oneLine(text, max = 60) {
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


function syncBlockChildren(block, container) {
  const children = Array.isArray(block.children) ? block.children : [];
  container.replaceChildren();
  for (const child of children) {
    const node = createBlockNode(child);
    if (node) container.appendChild(node);
  }
}

customElements.define("pu-group", GroupBlock);
