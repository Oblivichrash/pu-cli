// SPDX-License-Identifier: GPL-3.0-only

"use strict";

function subtaskFields(args) {
  if (typeof args === "string") return { who: "", agent: "", dir: "", prompt: args };
  if (!args || typeof args !== "object") {
    return { who: "", agent: "", dir: "", prompt: "" };
  }
  const agent = typeof args.agent === "string" ? args.agent : "";
  const dir = typeof args.dir === "string" ? args.dir : "";
  const ask = typeof args.ask === "string" ? args.ask : "";
  let prompt = typeof args.prompt === "string" ? args.prompt : "";
  if (!prompt) {
    const strings = Object.values(args).filter((v) => typeof v === "string" && v);
    prompt = strings.sort((a, b) => b.length - a.length)[0] || "";
  }
  return { who: ask, agent, dir, prompt };
}

class SubtaskBlock extends HTMLElement {
  connectedCallback() {
    if (this.dataset.built) return;
    this.dataset.built = "1";
    this.className = "block-subtask";

    const header = document.createElement("div");

    this.labelEl = document.createElement("span");
    this.labelEl.className = "subtask-label";
    this.labelEl.textContent = "Subtask";
    this.dirEl = document.createElement("span");
    this.dirEl.className = "subtask-dir";
    this.summaryEl = document.createElement("span");
    this.summaryEl.className = "subtask-summary";
    this.statusEl = document.createElement("span");
    this.statusEl.className = "subtask-status";

    header.append(this.labelEl, this.dirEl, this.summaryEl, this.statusEl);
    buildCollapsible(this, header);
    if (this._block) this.sync(this._block);
  }

  sync(block) {
    this._block = block;
    this.dataset.subtaskId = block.id || "";
    const { who, agent, dir, prompt } = subtaskFields(block.args);
    this.dirEl.textContent = who || dir || agent;
    this.dirEl.hidden = !who && !dir && !agent;
    const summary = oneLine(prompt);
    this.summaryEl.textContent = summary;
    this.summaryEl.hidden = !summary;
    this.statusEl.textContent = blockStatusText(block);
    syncCollapsible(this, block);
    this.#fillBody(block);
  }

  toggle() {
    toggleSelf(this);
  }

  #fillBody(block) {
    this.body.replaceChildren();
    const { who, agent, dir, prompt } = subtaskFields(block.args);
    if (who || agent || dir || prompt) {
      const asked = document.createElement("div");
      asked.className = "subtask-asked";
      if (who) {
        asked.appendChild(labelledPre("subtask-dir-row", "Asked of", who, ""));
      } else {
        if (agent) asked.appendChild(labelledPre("subtask-agent-row", "Agent", agent, ""));
        if (dir) asked.appendChild(labelledPre("subtask-dir-row", "Directory", dir, ""));
      }
      if (prompt) asked.appendChild(labelledPre("subtask-prompt-row", "Asked", prompt, ""));
      this.body.appendChild(asked);
    }
    if (block.status === "running" || block.status === "pending") return;
    this.body.appendChild(labelledPre(
        "subtask-answer",
        block.error ? "Error" : "Answer",
        block.error || block.output || "(no answer)",
        block.error ? "subtask-error" : ""));
  }
}

customElements.define("pu-subtask", SubtaskBlock);
