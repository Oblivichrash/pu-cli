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

class ActivityBlock extends GroupBlock {
  connectedCallback() {
    if (this.dataset.built) return;
    this.dataset.built = "1";
    this.className = "block-activity";

    const header = document.createElement("div");
    header.className = "block-header";
    this.summaryEl = document.createElement("span");
    this.summaryEl.className = "activity-summary";
    this.statusEl = document.createElement("span");
    this.statusEl.className = "tool-status";
    header.append(this.summaryEl, this.statusEl);

    const icon = document.createElement("span");
    icon.className = "toggle-icon";
    header.appendChild(icon);
    const body = document.createElement("div");
    body.className = "block-body";
    const childrenEl = document.createElement("div");
    childrenEl.className = "activity-children";
    body.appendChild(childrenEl);
    this.append(header, body);
    this.body = body;
    this.iconEl = icon;
    this._childrenEl = childrenEl;
    this.collapsible = true;
    header.onclick = () => toggleBlock(header);
    if (this._block) this.sync(this._block);
  }

  sync(block) {
    super.sync(block);
    if (!this.summaryEl) return;
    const children = Array.isArray(block.children) ? block.children : [];
    const reasoning = children.filter((child) => child && child.kind === BLOCK_TYPES.REASONING).length;
    const tools = children.filter((child) => child && child.kind === BLOCK_TYPES.TOOL).length;
    const parts = [];
    if (reasoning) parts.push(`${reasoning} thinking`);
    if (tools) parts.push(`${tools} tool${tools === 1 ? "" : "s"}`);
    this.summaryEl.textContent = parts.join(" · ") || "activity";
    this.statusEl.textContent = block.streaming
      ? "running…"
      : children.some((child) => child && (child.status === "pending" || child.status === "interrupted"))
        ? "interrupted"
        : "";
    syncCollapsible(this, block);
  }

  toggle() {
    toggleSelf(this);
  }
}

const BLOCK_NODES = {
  [BLOCK_TYPES.GROUP]: GroupBlock,
  [BLOCK_TYPES.ACTIVITY]: ActivityBlock,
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


function keyedChildrenKey(child, index) {
  return child.id || `${child.kind || child.type || "block"}:${index}`;
}

// Reconcile a container's children against a block list by identity, so a delta
// does not tear down and rebuild sibling nodes on every frame. Rebuilt nodes lose
// their open/closed state and make the transcript flicker; keeping them stable
// preserves block state during streaming.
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
customElements.define("pu-activity", ActivityBlock);
