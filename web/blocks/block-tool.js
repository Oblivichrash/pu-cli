// SPDX-License-Identifier: GPL-3.0-only

"use strict";

const SUMMARY_FIELDS = ["command", "path", "query", "pattern", "url"];

function summarizeArgs(args) {
  if (!args || typeof args !== "object") return "";
  for (const key of SUMMARY_FIELDS) {
    const value = args[key];
    if (typeof value === "string" && value) return value;
  }
  for (const value of Object.values(args)) {
    if (typeof value === "string" && value) return value;
  }
  const count = Object.keys(args).length;
  return count === 0 ? "" : count + " args";
}

function argumentRows(args) {
  if (typeof args === "string") return [["Arguments", args]];
  if (!args || typeof args !== "object") return [];
  const rows = [];
  for (const [key, value] of Object.entries(args)) {
    if (value === null || value === undefined) continue;
    const text = typeof value === "string" ? value : JSON.stringify(value);
    if (!text) continue;
    rows.push([key, text]);
  }
  return rows;
}

function pageSummary(page) {
  if (!page || typeof page !== "object") return "";
  const lines = page.lines;
  const stored = page.stored;
  if (!lines || !stored) return "";
  const shown = `${lines.first}\u2013${lines.last}`;
  const of = Number(lines.of) || 0;
  const kept = Number(stored.kept) || 0;
  const dropped = Number(stored.dropped) || 0;
  if (dropped === 0 && of === kept) return `lines ${shown} of ${of}`;
  const where = stored.kept_from === "the end" ? "first " : "last ";
  return `lines ${shown} of ${of}, ${where}${kept} kept`;
}

class ToolBlock extends HTMLElement {
  connectedCallback() {
    if (this.dataset.built) return;
    this.dataset.built = "1";
    this.className = "block-tool";

    const header = document.createElement("div");
    this.nameEl = document.createElement("span");
    this.nameEl.className = "tool-name";
    this.summaryEl = document.createElement("span");
    this.summaryEl.className = "tool-summary";
    this.statusEl = document.createElement("span");
    this.statusEl.className = "tool-status";
    this.pageEl = document.createElement("span");
    this.pageEl.className = "tool-page";
    header.append(this.nameEl, this.summaryEl, this.statusEl, this.pageEl);
    buildCollapsible(this, header);
    this.childrenEl = document.createElement("div");
    this.childrenEl.className = "block-children";
    this.body.appendChild(this.childrenEl);
    if (this._block) this.sync(this._block);
  }

  sync(block) {
    this._block = block;
    this.dataset.toolId = block.id || "";
    const summary = oneLine(summarizeArgs(block.args));
    this.nameEl.textContent = block.tool_name || block.name || "unknown";
    this.summaryEl.textContent = summary;
    this.summaryEl.hidden = !summary;
    const timing = Number.isFinite(Number(block.duration_ms))
      ? ` · ${Number(block.duration_ms)}ms`
      : "";
    this.statusEl.textContent = blockStatusText(block) + timing;
    const page = pageSummary(block.page);
    this.pageEl.textContent = page;
    this.pageEl.hidden = !page;
    if (block.collapsed === undefined) {
      block.collapsed = block.status === "done";
    }
    this.#fillBody(block);
    syncCollapsible(this, block);
  }

  toggle() {
    toggleSelf(this);
  }

  #fillBody(block) {
    // Rebuild only the small argument/result previews; keep the child container
    // stable so nested nodes are reconciled instead of recreated.
    const staticNodes = Array.from(this.body.children).filter(
        (node) => node !== this.childrenEl);
    for (const node of staticNodes) node.remove();
    for (const [label, text] of argumentRows(block.args)) {
      this.body.insertBefore(
          labelledPre("tool-args", label, text, ""), this.childrenEl);
    }
    if (block.agent && block.agent.name) {
      const who = block.agent.model
        ? `${block.agent.name} (${block.agent.model})`
        : String(block.agent.name);
      this.body.insertBefore(
          labelledPre("tool-args", "answered by", who, ""), this.childrenEl);
    }
    if (block.status !== "running" && block.status !== "pending") {
      const result = labelledPre(
          "tool-result",
          block.error ? "Error" : "Output",
          block.error || block.output || "(no output)", "");
      // A failed result takes the shared error note: a red rule in the margin.
      if (block.error) result.classList.add("note-error");
      this.body.insertBefore(result, this.childrenEl);
    }
    syncBlockChildren(block, this.childrenEl);
  }
}

customElements.define("pu-tool", ToolBlock);
