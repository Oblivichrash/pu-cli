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
    this.textEl = document.createElement("pre");
    this.textEl.className = "reasoning-text";
    this.childrenEl = document.createElement("div");
    this.childrenEl.className = "block-children";
    this.body.append(this.textEl, this.childrenEl);
    if (this._block) this.sync(this._block);
  }

  sync(block) {
    this._block = block;
    const text = String(block.text || "");
    const summary = latestNonEmptyLine(text);
    if (this.summaryEl.textContent !== summary) this.summaryEl.textContent = summary;
    this.summaryEl.title = text;
    this.summaryEl.hidden = !text;
    const atTail =
      this.summaryEl.scrollLeft + this.summaryEl.clientWidth >= this.summaryEl.scrollWidth - 2;
    if (atTail) this.summaryEl.scrollLeft = this.summaryEl.scrollWidth;
    this.statusEl.textContent = blockStatusText(block);
    if (this.textEl.textContent !== text) this.textEl.textContent = text;
    this.textEl.hidden = !text;
    syncBlockChildren(block, this.childrenEl);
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
