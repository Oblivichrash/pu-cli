// SPDX-License-Identifier: GPL-3.0-only

"use strict";

// A run of finished reasoning blocks is folded into a single collapsed entry.
// This is render-only: the blocks stay as separate children with their own ids
// and tool nesting, so provider boundaries and replay stay untouched.
const TRAJECTORY_MIN_BLOCKS = 3;

function isFoldableReasoning(block) {
  if (!block || block.kind !== BLOCK_TYPES.REASONING) return false;
  return !block.streaming && block.status !== "running";
}

function trajectoryRuns(blocks) {
  const runs = [];
  let start = -1;
  for (let i = 0; i <= blocks.length; i += 1) {
    if (i < blocks.length && isFoldableReasoning(blocks[i])) {
      if (start < 0) start = i;
      continue;
    }
    const length = i - start;
    if (start >= 0 && length >= TRAJECTORY_MIN_BLOCKS) {
      runs.push({ start, length });
    }
    start = -1;
  }
  return runs;
}

class TrajectoryBlock extends HTMLElement {
  connectedCallback() {
    if (this.dataset.built) return;
    this.dataset.built = "1";
    this.className = "block-trajectory";
    this._state = { collapsed: true };

    const header = document.createElement("div");
    this.countEl = document.createElement("span");
    this.countEl.className = "trajectory-count";
    header.append(this.countEl);
    buildCollapsible(this, header);

    this.childrenEl = document.createElement("div");
    this.childrenEl.className = "block-children";
    this.body.append(this.childrenEl);
    if (this._block) this.sync(this._block);
  }

  sync(view) {
    this._block = view;
    const blocks = view && Array.isArray(view.blocks) ? view.blocks : [];
    if (!this._state) this._state = { collapsed: true };
    const text = `${blocks.length} step${blocks.length === 1 ? "" : "s"}`;
    if (this.countEl.textContent !== text) this.countEl.textContent = text;
    syncKeyedChildren(blocks, this.childrenEl);
    syncCollapsible(this, this._state);
  }

  toggle() {
    this._state.collapsed = !this._state.collapsed;
    syncCollapsible(this, this._state);
  }
}

customElements.define("pu-trajectory", TrajectoryBlock);
