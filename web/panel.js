// SPDX-License-Identifier: GPL-3.0-only

"use strict";

const ENDPOINT_FIELDS = { type: "vendor-select", address: "endpoint-address" };

function setText(id, text) {
  const el = document.getElementById(id);
  if (el) el.textContent = text || "—";
}

function setSelectValue(id, value) {
  const el = document.getElementById(id);
  if (el) el.value = value || "";
  return el;
}

function setAddressValue(address) {
  const el = document.getElementById(ENDPOINT_FIELDS.address);
  if (!el) return;
  if (document.activeElement !== el) el.value = address || "";
}

function setEndpointLabel(vendor, model, address) {
  if (vendor) PU.vendorShown = vendor;
  setSelectValue(ENDPOINT_FIELDS.type, PU.vendorShown);
  if (address !== undefined) {
    setAddressValue(address);
    PU.endpointAddressShown = address || "";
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
    const route = vendorRoutes(vendor).find((item) => item.protocol === protocol);
    const offered = routeCapabilityNames(route && route.capabilities);
    if (offered) lines.push(`Route: ${offered}`);
    vendorEl.title = lines.join("\n");
  }

  if (modelEl) {
    const lines = [`Model: ${PU.endpointModelShown || "—"}`];
    const catalogue = modelCatalogueFor(vendor, protocol);
    const entry = modelEntryFor(vendor, protocol);
    if (!catalogue) {
      lines.push("Catalogue: not loaded yet");
    } else if (entry) {
      lines.push("Catalogue: listed");
    } else {
      lines.push("Catalogue: not listed; this model is kept from the current endpoint");
    }
    if (entry) {
      if (entry.label && entry.label !== entry.id) lines.push(`Name: ${entry.label}`);
      if (entry.summary) lines.push(`Summary: ${entry.summary}`);
      const caps = entry.capabilities || {};
      const offered = modelCapabilityNames(caps);
      if (offered) lines.push(`Supports: ${offered}`);
      if (caps.only_reasoning) lines.push("Reasoning only; plain text mode is not offered");
      const configured = contextWindowFor(vendor, PU.endpointModelShown);
      const reported = Number(caps.max_input_tokens);
      if (configured) {
        lines.push(`Context: configured ${configured.toLocaleString()} tokens`);
        if (reported > 0 && reported !== configured) {
          lines.push(`Catalogue reports ${reported.toLocaleString()} tokens`);
        }
      } else if (reported > 0) {
        lines.push(`Context: not configured; catalogue reports ${reported.toLocaleString()} tokens`);
      } else {
        lines.push("Context: no window configured or reported");
      }
      if (caps.credits) lines.push(`Catalogue credits: ${caps.credits}`);
    }
    lines.push("");
    lines.push("Change it in the gear sheet");
    modelEl.title = lines.join("\n");
  }

  if (thinkingEl) {
    const level = settingValue("thinking");
    const source = (PU.composer.settings || []).find((e) => e.name === "thinking");
    const from = source && source.source === "session" ? "this session" : "the agent";
    const offered = thinkingLevelsNow();
    const levels = offered.length > 2
      ? `This model answers ${offered.join(", ")}.`
      : "This model has not said which levels it answers, so auto and none are offered.";
    thinkingEl.title = level === null
      ? `No level in force; the vendor decides. ${levels}`
      : `Reasoning level: ${level} (${from}). ${levels} Change it in the gear sheet.`;
  }
}

function routeCapabilityNames(caps) {
  if (!caps) return "";
  const offered = [];
  if (caps.tool_calls) offered.push("tools");
  if (caps.file_input) offered.push("files");
  if (caps.image_input) offered.push("images");
  if (caps.structured_output) offered.push("structured output");
  if (caps.server_state) offered.push("remote continuation");
  return offered.join(", ");
}

function modelCapabilityNames(caps) {
  const offered = [];
  if (caps.tools) offered.push("tools");
  if (caps.images) offered.push("images");
  if (caps.reasoning) {
    const levels = Array.isArray(caps.efforts) ? caps.efforts : [];
    offered.push(levels.length > 0 ? `reasoning (${levels.join(", ")})` : "reasoning");
  }
  return offered.join(", ");
}

function thinkingLevelsNow() {
  // A level is a word the model's own template renders, so the menu offers the
  // model's own list rather than one the page keeps beside it.
  const entry = modelEntryFor(PU.vendorShown, PU.endpointProtocolShown || PU.protocolShown);
  const offered = entry && entry.capabilities ? entry.capabilities.efforts : null;
  return ["auto", "none"].concat(Array.isArray(offered) ? offered : []);
}

function modelCatalogueFor(vendor, protocol) {
  if (!vendor || !PU.modelCache) return null;
  const route = protocol || vendorDefaultProtocol(vendor);
  return PU.modelCache.get(vendor + "\u0000" + route) || null;
}

function modelEntryFor(vendor, protocol) {
  if (!PU.endpointModelShown) return null;
  const catalogue = modelCatalogueFor(vendor, protocol);
  if (!catalogue) return null;
  return catalogue.models.find((m) => m.id === PU.endpointModelShown) || null;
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
