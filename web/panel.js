// SPDX-License-Identifier: GPL-3.0-only

"use strict";

const ENDPOINT_FIELDS = { type: "vendor-select", host: "endpoint-address" };

function setText(id, text) {
  const el = document.getElementById(id);
  if (el) el.textContent = text || "—";
}

function setSelectValue(id, value) {
  const el = document.getElementById(id);
  if (el) el.value = value || "";
  return el;
}

function setHostValue(host) {
  const el = document.getElementById(ENDPOINT_FIELDS.host);
  if (!el) return;
  if (document.activeElement !== el) el.value = host || "";
}

function setEndpointLabel(vendor, model, host) {
  if (vendor) PU.vendorShown = vendor;
  setSelectValue(ENDPOINT_FIELDS.type, PU.vendorShown);
  if (host !== undefined) {
    setHostValue(host);
    PU.endpointAddressShown = host || "";
  }
  if (model) PU.endpointModelShown = model;
  renderStatusBar();
  renderContextBar();
}

function renderStatusBar() {
  setText("status-vendor", PU.vendorShown || "");
  setText("status-model", PU.endpointModelShown || "");

  const thinking = settingValue("thinking");
  setText("status-thinking", thinking === null ? "—" : String(thinking));

  renderContextBar();
  renderStatusTitles();
}

function renderStatusTitles() {
  const vendorEl = document.getElementById("status-vendor");
  const modelEl = document.getElementById("status-model");
  const thinkingEl = document.getElementById("status-thinking");
  const vendor = PU.vendorShown || "";
  const protocol = PU.endpointProtocolShown || PU.protocolShown || vendorDefaultProtocol(vendor);
  const address = PU.endpointAddressShown || routeAddress(vendor, protocol);

  if (vendorEl) {
    const lines = [`Vendor: ${vendor || "—"}`, `Protocol: ${protocol || "—"}`];
    if (address) lines.push(`Address: ${address}`);
    vendorEl.title = lines.join("\n");
  }

  if (modelEl) {
    const lines = [`Model: ${PU.endpointModelShown || "—"}`];
    const entry = modelEntryFor(vendor, protocol);
    if (entry) {
      if (entry.label && entry.label !== entry.id) lines.push(`Name: ${entry.label}`);
      if (entry.summary) lines.push(entry.summary);
      const caps = entry.capabilities || {};
      const offered = [];
      if (caps.tools) offered.push("tools");
      if (caps.images) offered.push("images");
      if (caps.reasoning) offered.push(caps.effort ? `reasoning (${caps.effort})` : "reasoning");
      if (offered.length) lines.push(`Supports: ${offered.join(", ")}`);
      if (Number(caps.max_input_tokens) > 0) {
        lines.push(`Catalogue window: ${Number(caps.max_input_tokens).toLocaleString()} tokens`);
      }
      if (caps.credits) lines.push(`Credits: ${caps.credits}`);
    }
    lines.push("Change it in the gear sheet");
    modelEl.title = lines.join("\n");
  }

  if (thinkingEl) {
    const level = settingValue("thinking");
    const source = (PU.composer.settings || []).find((e) => e.name === "thinking");
    const from = source && source.source === "session" ? "this session" : "the agent";
    thinkingEl.title = level === null
      ? "No level in force; the vendor decides"
      : `Reasoning level: ${level} (${from}). Change it in the gear sheet.`;
  }
}

function modelEntryFor(vendor, protocol) {
  if (!PU.modelCache || !PU.endpointModelShown) return null;
  const direct = PU.modelCache.get(vendor + "\u0000" + protocol);
  if (direct) {
    const found = direct.models.find((m) => m.id === PU.endpointModelShown);
    if (found) return found;
  }
  for (const [key, entry] of PU.modelCache) {
    if (key !== vendor && !key.startsWith(vendor + "\u0000")) continue;
    const found = entry.models.find((m) => m.id === PU.endpointModelShown);
    if (found) return found;
  }
  return null;
}

function tokenLine(prompt, cached) {
  if (!Number.isFinite(prompt)) return "";
  let line = `${prompt.toLocaleString()} tokens`;
  if (Number.isFinite(cached) && prompt > 0 && cached > 0) {
    line += `  ·  ${Math.round((cached / prompt) * 100)}% cached`;
  }
  return line;
}

function attachUsageToOpenReply(payload) {
  if (!Number.isFinite(Number(payload.prompt_tokens))) return;
  const el = PU.currentAssistantEl;
  if (!el) return;
  el.querySelectorAll(".msg-usage").forEach((old) => old.remove());
  const foot = el.querySelector(".msg-bubble > .msg-foot");
  if (foot) foot.appendChild(usageLineNode(payload));
  else {
    const line = document.createElement("div");
    line.className = "msg-foot";
    line.appendChild(usageLineNode(payload));
    (el.querySelector(".msg-bubble") || el).appendChild(line);
  }
}

function showUsage(payload) {
  if (!payload) return;
  if (payload.total) renderUsageTotal(payload.total);
  attachUsageToOpenReply(payload);
  const prompt = Number(payload.prompt_tokens);
  const completion = Number(payload.completion_tokens);
  const cached = Number(payload.cached_tokens);
  if (!Number.isFinite(prompt)) {
    PU.lastTurnPrompt = null;
    PU.lastTurnCached = null;
    PU.lastTurnLine = "";
    renderStatusBar();
    renderContextBar();
    return;
  }
  PU.lastTurnLine =
      tokenLine(prompt, cached) +
      (Number.isFinite(completion) ? `  ·  +${completion.toLocaleString()}` : "");
  PU.lastTurnPrompt = prompt;
  PU.lastTurnCached = Number.isFinite(cached) ? cached : null;
  renderStatusBar();
  renderContextBar();
}

function renderContextBar() {
  const fill = document.getElementById("usage-fill");
  const barEl = document.getElementById("status-usage");
  if (!fill || !barEl) return;
  const prompt = PU.lastTurnPrompt;
  const window = contextWindowFor(PU.vendorShown, PU.endpointModelShown);

  if (!Number.isFinite(prompt)) {
    setText("usage-text", "—");
    fill.style.width = "0";
    fill.className = "";
    barEl.className = "status-item usage";
    barEl.title = "How much context the last reply ran against";
    return;
  }

  setText("usage-text", window
      ? `${prompt.toLocaleString()} / ${window.toLocaleString()}`
      : `${prompt.toLocaleString()} tok`);

  if (!window) {
    fill.style.width = "0";
    fill.className = "";
    barEl.className = "status-item usage";
    renderUsageTitle();
    return;
  }

  const ratio = Math.min(prompt / window, 1);
  fill.style.width = (ratio * 100).toFixed(1) + "%";
  const level = ratio > 0.85 ? "high" : (ratio > 0.6 ? "warn" : "");
  fill.className = level;
  barEl.className = "status-item usage" + (level ? " " + level : "");
  renderUsageTitle();
}

function renderUsageTitle() {
  const barEl = document.getElementById("status-usage");
  if (!barEl) return;
  const prompt = PU.lastTurnPrompt;
  if (!Number.isFinite(prompt)) return;
  const window = contextWindowFor(PU.vendorShown, PU.endpointModelShown);
  const lines = [PU.lastTurnLine || `${prompt.toLocaleString()} tokens`];
  if (window) {
    lines.push(`${Math.round(Math.min(prompt / window, 1) * 100)}% of ${window.toLocaleString()} tokens`);
  } else {
    lines.push("this model reports no window to measure it against");
  }
  const cached = PU.lastTurnCached;
  if (Number.isFinite(cached) && prompt > 0) {
    const share = Math.min(cached / prompt, 1);
    lines.push(
        `${cached.toLocaleString()} came from the cache, so about ` +
        `${Math.round((1 - share) * 100)}% of this prompt was billed at the full rate`);
  }
  const total = PU.usageTotal;
  if (total) {
    const sum = (value) => (Number.isFinite(Number(value)) ? Number(value) : 0);
    lines.push("");
    lines.push(
        `${sum(total.turns)} turn${sum(total.turns) === 1 ? "" : "s"}  ·  ` +
        `${sum(total.prompt_tokens).toLocaleString()} prompt  ·  ` +
        `${sum(total.completion_tokens).toLocaleString()} completion`);
    if (sum(total.cached_tokens) > 0) {
      lines.push(`${sum(total.cached_tokens).toLocaleString()} tokens came from the cache`);
    }
    if (total.cost && Number.isFinite(Number(total.cost.amount))) {
      lines.push(`${Number(total.cost.amount)} ${total.cost.unit || ""}`.trim());
    } else if (sum(total.priced_turns) > 0) {
      lines.push(`price not summed (${sum(total.priced_turns)} of ${sum(total.turns)} turns priced)`);
    } else {
      lines.push("no vendor here reported a price");
    }
  }
  barEl.title = lines.join("\n");
}

function renderUsageTotal(total) {
  PU.usageTotal = total && Number.isFinite(Number(total.turns)) ? total : null;
  renderUsageTitle();
}

function renderToolList(tools) {
  const list = document.getElementById("panel-tools");
  if (!list) return;
  list.replaceChildren();

  const count = Array.isArray(tools) ? tools.length : 0;
  setText("status-tools", count === 0 ? "no tools" : `${count} tool${count === 1 ? "" : "s"}`);
  const toolsEl = document.getElementById("status-tools");
  if (toolsEl && count > 0) toolsEl.title = tools.join(", ");

  if (count === 0) {
    const li = document.createElement("li");
    li.textContent = "—";
    li.style.color = "var(--ink-light)";
    list.appendChild(li);
    return;
  }
  for (const name of tools) {
    const li = document.createElement("li");
    li.textContent = name;
    if (name.startsWith("mcp.")) {
      const src = document.createElement("span");
      src.className = "tool-src";
      src.textContent = "mcp";
      li.appendChild(src);
    }
    list.appendChild(li);
  }
}
