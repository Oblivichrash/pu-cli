// SPDX-License-Identifier: GPL-3.0-only

"use strict";

function renderMath(text, display) {
  if (typeof katex === "undefined") {
    const escaped = String(text).replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
    return display ? `<span class="katex-display">${escaped}</span>` : escaped;
  }
  return katex.renderToString(text, {displayMode: display, throwOnError: false, strict: "ignore"});
}

marked.use({
  extensions: [{
    name: "math",
    level: "inline",
    start(src) {
      const i = src.indexOf("$");
      return i === -1 ? undefined : i;
    },
    tokenizer(src) {
      const display = /^\$\$([\s\S]+?)\$\$/.exec(src);
      const inline = !display && /^\$(?!\s)((?:\\.|[^$\\])+?)\$(?!\s)/.exec(src);
      const m = display || inline;
      if (!m) return undefined;
      return {type: "math", raw: m[0], text: m[1].trim(), display: Boolean(display)};
    },
    renderer(token) {
      return renderMath(token.text, token.display);
    }
  }]
});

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
    this.labelEl.textContent = "Reasoning";
    this.statusEl = document.createElement("span");
    this.statusEl.className = "tool-status";
    header.append(this.labelEl, this.statusEl);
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
    const text = String(block.text || "");
    if (block.streaming) {
      this.textContent = text;
      return;
    }
    this.innerHTML = renderMarkdown(text);
  }
}

customElements.define("pu-reasoning", ReasoningBlock);
customElements.define("pu-text", TextBlock);
