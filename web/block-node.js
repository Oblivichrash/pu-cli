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
    if (!this._childrenEl) {
      this._childrenEl = document.createElement("div");
      this._childrenEl.className = "block-children";
      this.replaceChildren(this._childrenEl);
    }
    syncBlockChildren(block, this._childrenEl);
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

function latestNonEmptyLine(text, max = 60) {
  const lines = String(text ?? "").split(/\r?\n/);
  for (let i = lines.length - 1; i >= 0; i -= 1) {
    const line = lines[i].replace(/\s+/g, " ").trim();
    if (line) return line.length > max ? line.slice(-max) : line;
  }
  return "";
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


function keyedChildrenKey(child, index) {
  return child.id || `${child.kind || child.type || "block"}:${index}`;
}

// Reconcile a container's children against a block list by identity, so a
// reasoning delta does not tear down and rebuild the nested tool nodes on every
// frame. Rebuilt nodes lose their open/closed state and make the transcript
// flicker; keeping them stable is what lets tools fold with their reasoning.
function syncKeyedChildren(children, container, nodeMap) {
  const keyToNode = nodeMap instanceof Map
    ? nodeMap
    : (container._keyedNodes || (container._keyedNodes = new Map()));
  const wanted = new Set();

  children.forEach((child, index) => {
    const key = keyedChildrenKey(child, index);
    wanted.add(key);
    let node = keyToNode.get(key);
    if (!node) {
      node = createBlockNode(child);
      if (!node) return;
      keyToNode.set(key, node);
    } else {
      node.sync(child);
    }
    if (container.childNodes[index] !== node) {
      container.insertBefore(node, container.childNodes[index] || null);
    }
  });

  for (const [key, node] of keyToNode) {
    if (!wanted.has(key)) {
      if (node.isConnected) node.remove();
      keyToNode.delete(key);
    }
  }
  while (container.childNodes.length > children.length) {
    container.removeChild(container.lastChild);
  }
}

function syncBlockChildren(block, container) {
  const children = Array.isArray(block.children) ? block.children : [];
  syncKeyedChildren(children, container);
}

customElements.define("pu-group", GroupBlock);
