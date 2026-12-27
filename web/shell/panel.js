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
  tools: "panel-tools",
  toolsHeading: "tools-heading",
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
  const canDisable = !caps || caps.can_disable_reasoning !== false;
  const onlyReasoning = Boolean(caps && caps.only_reasoning);
  const named = String(PU.modelBindingParamsShown.reasoning_effort || "auto");
  const fromCatalogue = caps && Array.isArray(caps.efforts) ? caps.efforts : [];
  const fromRoute = routeEffortsNow(product, route);
  const offered = (fromCatalogue.length > 0 ? fromCatalogue : fromRoute)
    .filter((level) => level !== "auto");
  const available = canDisable ? offered : offered.filter((level) => level !== "off");
  const levels = onlyReasoning
    ? available.filter((level) => level !== "off") : ["auto"].concat(available);
  if (levels.length > 0) return levels;
  if (onlyReasoning && named !== "auto" && named !== "off") return [named];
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
  attachUsageToOpenReply(payload);
  const prompt = Number(payload.prompt_tokens);
  const completion = Number(payload.completion_tokens);
  const cached = Number(payload.cached_tokens);
  const total = Number(payload.total_tokens);
  if (!Number.isFinite(prompt)) {
    PU.lastTurnPrompt = null;
    PU.lastTurnCached = null;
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
  renderAgentStatus();
}

function contextMeasure() {
  // The bar gauges one reply against the model's window: a session total is
  // not bounded by a single window and would only ever read as full.
  const prompt = PU.lastTurnPrompt;
  const window = contextWindowFor();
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
}

function renderToolList(tools) {
  const list = document.getElementById("panel-tools");
  if (!list) return;
  list.replaceChildren();

  const count = Array.isArray(tools) ? tools.length : 0;
  const heading = document.getElementById(AGENT_STATUS_FIELDS.toolsHeading);
  if (heading) heading.textContent = "Tools";
  const note = document.getElementById("tools-note");
  if (note) note.textContent = count === 0
      ? "No tools are available in this conversation."
      : `${count} tools are available in this conversation. Items marked "mcp" come from an MCP server.`;

  if (count === 0) return;
  tools.forEach((name, index) => {
    const li = document.createElement("li");
    const num = document.createElement("span");
    num.className = "tool-no";
    num.textContent = String(index + 1).padStart(2, "0");
    const text = document.createElement("span");
    text.className = "tool-name";
    text.textContent = name;
    li.append(num, text);
    if (name.startsWith("mcp.")) {
      const src = document.createElement("span");
      src.className = "tool-src";
      src.textContent = "mcp";
      li.appendChild(src);
    }
    list.appendChild(li);
  });
}
