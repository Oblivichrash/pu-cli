// SPDX-License-Identifier: GPL-3.0-only

"use strict";

function renderMarkdown(text) {
  const html = marked.parse(String(text || ""));
  const holder = document.createElement("div");
  holder.innerHTML = DOMPurify.sanitize(html);
  for (const pre of holder.querySelectorAll("pre")) {
    const code = pre.firstElementChild;
    const language = code && code.className.startsWith("language-")
      ? code.className.slice("language-".length)
      : "";
    if (!language) continue;
    const name = document.createElement("span");
    name.className = "code-lang";
    name.textContent = language;
    pre.classList.add("has-lang");
    pre.prepend(name);
  }
  return holder.innerHTML;
}

class ReasoningBlock extends HTMLElement {
  connectedCallback() {
    if (this.dataset.built) return;
    this.dataset.built = "1";
    this.className = "block-thinking";

    const header = document.createElement("div");
    this.labelEl = document.createElement("span");
    this.labelEl.className = "reasoning-label";
    this.labelEl.textContent = "Thinking";
    this.summaryEl = document.createElement("span");
    this.summaryEl.className = "reasoning-summary";
    this.statusEl = document.createElement("span");
    this.statusEl.className = "tool-status";
    header.append(this.labelEl, this.summaryEl, this.statusEl);
    buildCollapsible(this, header);
    if (this._block) this.sync(this._block);
  }

  sync(block) {
    this._block = block;
    const text = String(block.text || "");
    this.summaryEl.textContent = oneLine(text);
    this.summaryEl.hidden = !text;
    this.statusEl.textContent = blockStatusText(block);
    this.body.replaceChildren();
    if (text) {
      const pre = document.createElement("pre");
      pre.className = "reasoning-text";
      pre.textContent = text;
      this.body.appendChild(pre);
    }
    const children = document.createElement("div");
    children.className = "block-children";
    syncBlockChildren(block, children);
    this.body.appendChild(children);
    syncCollapsible(this, block);
  }

  toggle() {
    toggleSelf(this);
  }
}

class TextBlock extends HTMLElement {
  connectedCallback() {
    if (this.dataset.built) return;
    this.dataset.built = "1";
    this.className = "block-text";
    if (this._block) this.sync(this._block);
  }

  sync(block) {
    this._block = block;
    const text = String(block.text || block.content || "");
    if (block.streaming) {
      this.textContent = text;
      return;
    }
    this.innerHTML = renderMarkdown(text);
  }
}

customElements.define("pu-reasoning", ReasoningBlock);
customElements.define("pu-text", TextBlock);
