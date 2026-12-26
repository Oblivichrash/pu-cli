// SPDX-License-Identifier: GPL-3.0-only

"use strict";

const ENDPOINT_FIELDS = { type: "product-select", address: "model-binding-address" };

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

const AGENT_STATUS_FIELDS = {
  name: "agent-status-name",
  route: "agent-status-route",
  model: "agent-status-model",
  usage: "agent-status-usage",
  tools: "panel-tools",
  fill: "usage-fill",
  agentBtn: "agent-open",
  hoverProduct: "agent-hover-product",
  hoverModel: "agent-hover-model",
  hoverContext: "agent-hover-context",
  hoverContextValue: "agent-hover-context-value",
};

function setModelBindingLabel(product, model, address) {
  if (product) PU.productShown = product;
  setSelectValue(ENDPOINT_FIELDS.type, PU.productShown);
  if (address !== undefined) {
    setAddressValue(address);
    PU.modelBindingAddressShown = address || "";
  }
  if (model) PU.modelBindingModelShown = model;
  renderAgentStatus();
}

function renderAgentStatus() {
  renderComposerIdentity();
  renderContextBar();
  renderStatusTitles();
}

function renderComposerIdentity() {
  const btn = document.getElementById("agent-open");
  const badge = document.getElementById("agent-badge");
  if (!btn) return;
  const product = PU.productShown || "";
  const model = PU.modelBindingModelShown || "";
  const label = [product, model].filter(Boolean).join(" · ") || "Configure this model";
  btn.setAttribute("aria-label", label);
  const assistantLabel = [PU.modelBindingModelShown, PU.productShown].filter(Boolean).join(" · ") || "Assistant";
  if (PU.composer.messagesEl) {
    for (const avatar of PU.composer.messagesEl.querySelectorAll(".msg.assistant > .msg-avatar")) {
      avatar.title = assistantLabel;
      avatar.setAttribute("aria-label", assistantLabel);
    }
  }
  const hoverProduct = document.getElementById(AGENT_STATUS_FIELDS.hoverProduct);
  const hoverModel = document.getElementById(AGENT_STATUS_FIELDS.hoverModel);
  if (hoverProduct) hoverProduct.textContent = product || "—";
  if (hoverModel) hoverModel.textContent = model || "—";
  if (badge) {
    const hue = [...label].reduce((acc, ch) => (acc * 31 + ch.codePointAt(0)) % 360, 7);
    badge.style.background = product || model ? `hsl(${hue} 42% 52%)` : "var(--border)";
  }
}

function renderStatusTitles() {
  const product = PU.productShown || "";
  const protocol = PU.modelBindingProtocolShown || PU.protocolShown || productDefaultProtocol(product);
  const address = PU.modelBindingAddressShown || routeAddress(product, protocol);

  const routeLines = [`Product: ${product || "—"}`, `Protocol: ${protocol || "—"}`];
  if (address) routeLines.push(`Address: ${address}`);
  setLines(AGENT_STATUS_FIELDS.route, routeLines);

  const modelLines = [`Model: ${PU.modelBindingModelShown || "—"}`];
  const catalogue = modelCatalogueFor(product, protocol);
  const entry = modelEntryFor(product, protocol);
  if (!catalogue) {
    modelLines.push("Catalogue: not loaded yet");
  } else if (entry) {
    modelLines.push("Catalogue: listed");
  } else {
    modelLines.push("Catalogue: not listed; this model is kept from the current endpoint");
  }
  if (entry) {
    if (entry.label && entry.label !== entry.id) modelLines.push(`Name: ${entry.label}`);
    if (entry.summary) modelLines.push(`Summary: ${entry.summary}`);
    const caps = entry.capabilities || {};
    const offered = modelCapabilityNames(caps);
    if (offered) modelLines.push(`Supports: ${offered}`);
    if (caps.only_reasoning) modelLines.push("Reasoning only; plain text mode is not offered");
    const configured = contextWindowFor(product, PU.modelBindingModelShown);
    const reported = Number(caps.max_input_tokens);
    if (configured) {
      modelLines.push(`Context: configured ${configured.toLocaleString()} tokens`);
      if (reported > 0 && reported !== configured) {
        modelLines.push(`Catalogue reports ${reported.toLocaleString()} tokens`);
      }
    } else if (reported > 0) {
      modelLines.push(`Context: not configured; catalogue reports ${reported.toLocaleString()} tokens`);
    } else {
      modelLines.push("Context: no window configured or reported");
    }
    if (caps.credits) modelLines.push(`Catalogue credits: ${caps.credits}`);
  }
  setLines(AGENT_STATUS_FIELDS.model, modelLines);
  setLines(AGENT_STATUS_FIELDS.name, [[product, PU.modelBindingModelShown || ""].filter(Boolean).join(" · ") || "—"]);
}

function setLines(id, lines) {
  const el = document.getElementById(id);
  if (!el) return;
  el.textContent = "";
  for (const line of lines) {
    const row = document.createElement("div");
    if (line === "") {
      row.className = "agent-status-sep";
    } else {
      row.textContent = line;
    }
    el.appendChild(row);
  }
}

function modelCapabilityNames(caps) {
  const offered = [];
  if (caps.tools) offered.push("tools");
  if (caps.images) offered.push("images");
  if (caps.structured_output) offered.push("structured output");
  if (caps.thinking) offered.push("thinking");
  if (caps.reasoning) {
    const levels = Array.isArray(caps.efforts) ? caps.efforts : [];
    offered.push(levels.length > 0 ? `reasoning (${levels.join(", ")})` : "reasoning");
  }
  return offered.join(", ");
}

function routeEffortsNow(product, protocol) {
  const route = productRoutes(product).find((item) => item.protocol === protocol);
  return route && Array.isArray(route.efforts) ? route.efforts : [];
}

function reasoningLevelsNow() {
  const product = (PU.composer.productSelect ? PU.composer.productSelect.value : "") || PU.productShown;
  const route = modelQueryRoute(product);
  const catalogue = modelCatalogueFor(product, route);
  const menu = document.getElementById("md-name");
  const typed = document.getElementById("md-typed");
  const model = PU.modelTyped ? (typed ? typed.value.trim() : "")
    : (menu ? menu.value : PU.modelBindingModelShown);
  const entry = catalogue && model ? catalogue.models.find((item) => item.id === model) : null;
  const caps = entry && entry.capabilities ? entry.capabilities : null;
  const fromCatalogue = caps && Array.isArray(caps.efforts) ? caps.efforts : [];
  const fromRoute = routeEffortsNow(product, route);
  const offered = (fromCatalogue.length > 0 ? fromCatalogue : fromRoute)
    .filter((level) => level !== "auto");
  const canDisable = !caps || caps.can_disable_reasoning !== false;
  const available = canDisable ? offered : offered.filter((level) => level !== "off");
  const levels = caps && caps.only_reasoning
    ? available.filter((level) => level !== "off") : ["auto"].concat(available);
  if (levels.length > 0) return levels;
  const named = String(PU.modelBindingParamsShown.reasoning_effort || "auto");
  if (caps && caps.only_reasoning && named && named !== "auto" && named !== "off") return [named];
  return ["auto"];
}

function modelCatalogueFor(product, protocol) {
  if (!product || !PU.modelCache) return null;
  const route = protocol || productDefaultProtocol(product);
  return PU.modelCache.get(product + "\u0000" + route) || null;
}

function modelEntryFor(product, protocol) {
  if (!PU.modelBindingModelShown) return null;
  const catalogue = modelCatalogueFor(product, protocol);
  if (!catalogue) return null;
  return catalogue.models.find((m) => m.id === PU.modelBindingModelShown) || null;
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
  const foot = el.querySelector(".msg-bubble > .msg-foot");
  const meta = metadataLineNode(payload, payload.timestamp);
  if (foot) {
    const old = foot.querySelector(".msg-meta");
    if (old) old.remove();
    foot.appendChild(meta);
  } else {
    (el.querySelector(".msg-bubble") || el).appendChild(assistantFootNode(el, payload, payload.timestamp));
  }
}

function showUsage(payload) {
  if (!payload) return;
  if (payload.total) renderUsageTotal(payload.total);
  attachUsageToOpenReply(payload);
  const prompt = Number(payload.prompt_tokens);
  const completion = Number(payload.completion_tokens);
  const cached = Number(payload.cached_tokens);
  const total = Number(payload.total_tokens);
  if (!Number.isFinite(prompt)) {
    PU.lastTurnPrompt = null;
    PU.lastTurnCached = null;
    PU.lastTurnProduct = "";
    PU.lastTurnModel = "";
    PU.lastTurnLine = "";
    renderAgentStatus();
    return;
  }
  PU.lastTurnLine =
      tokenLine(prompt, cached) +
      (Number.isFinite(completion) ? `  ·  +${completion.toLocaleString()}` : "") +
      (Number.isFinite(total) ? `  ·  ${total.toLocaleString()} total` : "");
  PU.lastTurnPrompt = prompt;
  PU.lastTurnCached = Number.isFinite(cached) ? cached : null;
  const binding = payload.binding && typeof payload.binding === "object" ? payload.binding : {};
  PU.lastTurnProduct = String(binding.product || payload.product || "");
  PU.lastTurnModel = String(binding.model || payload.model || "");
  renderAgentStatus();
}

function spentTokens(total) {
  if (!total) return null;
  const value = (v) => (v === null || v === undefined || v === "" ? null : Number(v));
  const all = value(total.total_tokens);
  if (Number.isFinite(all) && all > 0) return all;
  const prompt = value(total.prompt_tokens);
  const completion = value(total.completion_tokens);
  if (Number.isFinite(prompt) && Number.isFinite(completion)) return prompt + completion;
  if (Number.isFinite(prompt) && prompt > 0) return prompt;
  return Number.isFinite(all) ? all : null;
}

function sumUsage(value) {
  return Number.isFinite(Number(value)) ? Number(value) : 0;
}

function elapsedLine(ms) {
  if (ms < 1000) return `${ms} ms`;
  const seconds = ms / 1000;
  if (seconds < 60) return `${seconds.toFixed(1)}s`;
  const minutes = Math.floor(seconds / 60);
  if (minutes < 60) return `${minutes}m ${Math.round(seconds % 60)}s`;
  const hours = Math.floor(minutes / 60);
  return `${hours}h ${minutes % 60}m`;
}

function contextMeasure() {
  // The bar gauges one reply against the model's window: a session total is
  // not bounded by a single window and would only ever read as full.
  const prompt = PU.lastTurnPrompt;
  const window = contextWindowFor(PU.lastTurnProduct || PU.productShown,
                                  PU.lastTurnModel || PU.modelBindingModelShown);
  const ratio = Number.isFinite(prompt) && window ? Math.min(prompt / window, 1) : null;
  const percent = Number.isFinite(prompt) && window ? Math.round((prompt / window) * 100) : null;
  const level = ratio === null ? "" : (ratio > 0.85 ? "high" : (ratio > 0.6 ? "warn" : ""));
  const text = !Number.isFinite(prompt) ? ""
      : window ? `${prompt.toLocaleString()} / ${window.toLocaleString()} (${percent}%)`
      : `${prompt.toLocaleString()} tok`;
  return { prompt, window, ratio, percent, level, text };
}

function renderContextBar() {
  const measure = contextMeasure();
  const fill = document.getElementById(AGENT_STATUS_FIELDS.fill);
  if (fill) {
    fill.style.width = measure.ratio === null ? "0" : (measure.ratio * 100).toFixed(1) + "%";
    fill.className = measure.level;
  }
  const agentBtn = document.getElementById(AGENT_STATUS_FIELDS.agentBtn);
  if (agentBtn) {
    agentBtn.classList.toggle("warn", measure.level === "warn");
    agentBtn.classList.toggle("high", measure.level === "high");
    agentBtn.title = measure.text
        ? `Context ${measure.text} — last reply`
        : "How much context the last reply ran against";
  }
  const hoverContext = document.getElementById(AGENT_STATUS_FIELDS.hoverContext);
  const hoverContextValue = document.getElementById(AGENT_STATUS_FIELDS.hoverContextValue);
  if (hoverContext && hoverContextValue) {
    hoverContext.hidden = !measure.text;
    hoverContextValue.textContent = measure.text || "—";
  }
  renderUsageLines();
}

function renderUsageLines() {
  const lines = [];

  const measure = contextMeasure();
  const prompt = measure.prompt;
  if (Number.isFinite(prompt)) {
    lines.push("This reply");
    lines.push(PU.lastTurnLine || `${prompt.toLocaleString()} tokens`);
    lines.push(measure.window
        ? `${measure.percent}% of ${measure.window.toLocaleString()} tokens`
        : "this model reports no window to measure it against");
    const cached = PU.lastTurnCached;
    if (Number.isFinite(cached) && prompt > 0) {
      const share = Math.min(cached / prompt, 1);
      lines.push(
          `${cached.toLocaleString()} came from the cache, so about ` +
          `${Math.round((1 - share) * 100)}% of this prompt was billed at the full rate`);
    }
  }

  const total = PU.usageTotal;
  if (total) {
    const turns = sumUsage(total.turns);
    if (lines.length > 0) lines.push("");
    lines.push(`This session  ·  ${turns} turn${turns === 1 ? "" : "s"}`);
    lines.push(
        `${sumUsage(total.prompt_tokens).toLocaleString()} prompt  ·  ` +
        `${sumUsage(total.completion_tokens).toLocaleString()} completion  ·  ` +
        `${sumUsage(total.total_tokens).toLocaleString()} total`);
    if (sumUsage(total.rounds) > 0) {
      lines.push(`${sumUsage(total.rounds)} provider calls`);
    }
    if (sumUsage(total.duration_ms) > 0) {
      lines.push(`${elapsedLine(sumUsage(total.duration_ms))} elapsed`);
    }
    if (sumUsage(total.cached_tokens) > 0) {
      lines.push(`${sumUsage(total.cached_tokens).toLocaleString()} tokens came from the cache`);
    }
    if (total.cost && Number.isFinite(Number(total.cost.amount))) {
      lines.push(`${Number(total.cost.amount)} ${total.cost.unit || ""}`.trim());
    } else if (sumUsage(total.priced_turns) > 0) {
      lines.push(`price not summed (${sumUsage(total.priced_turns)} of ${turns} turns priced)`);
    } else {
      lines.push("no product here reported a price");
    }
  }

  const spent = spentTokens(total);
  if (Number.isFinite(spent)) lines.push(`Spent  ·  ${spent.toLocaleString()} tok`);
  if (lines.length === 0) lines.push("What this session has spent");

  const level = measure.level;
  const usageEl = document.getElementById(AGENT_STATUS_FIELDS.usage);
  if (usageEl) usageEl.className = "agent-status-lines usage" + (level ? " " + level : "");
  setLines(AGENT_STATUS_FIELDS.usage, lines);
}

function renderUsageTotal(total) {
  PU.usageTotal = total && Number.isFinite(Number(total.turns)) ? total : null;
  renderContextBar();
}

function renderToolList(tools) {
  const list = document.getElementById("panel-tools");
  if (!list) return;
  list.replaceChildren();

  const count = Array.isArray(tools) ? tools.length : 0;
  const heading = document.getElementById("agent-status-tools-heading");
  if (heading) heading.textContent = count === 0 ? "Tools" : `Tools · ${count}`;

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
