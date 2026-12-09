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
  const Node = block.kind === "trajectory"
    ? TrajectoryBlock
    : (BLOCK_NODES[block.kind] || BLOCK_NODES[block.type]);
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
  wrapper.iconEl.classList.toggle("expanded", !block.collapsed);
  wrapper.iconEl.textContent = "›";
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
  syncRenderedBlocks(children, container);
}

// Runs of finished reasoning blocks get a render-only collapsed wrapper. The
// wrapper is keyed by its first block so deltas do not rebuild the DOM; the
// stored blocks stay separate with their own ids and tool children.
function syncRenderedBlocks(blocks, container, nodeMap) {
  const runs = trajectoryRuns(blocks);
  const views = [];
  const covered = new Set();

  for (const run of runs) {
    for (let i = run.start; i < run.start + run.length; i += 1) covered.add(i);
    const members = blocks.slice(run.start, run.start + run.length);
    views.push({
      id: `trajectory:${keyedChildrenKey(members[0], run.start)}`,
      kind: "trajectory",
      blocks: members,
    });
  }
  blocks.forEach((block, index) => {
    if (covered.has(index)) return;
    views.push(block);
  });

  syncKeyedChildren(views, container, nodeMap);
}

customElements.define("pu-group", GroupBlock);
