// SPDX-License-Identifier: GPL-3.0-only

"use strict";

const ADDRESS_INPUT_ID = "model-binding-address";
const TOOLS_HEADING_ID = "tools-heading";

function setSelectValue(id, value) {
  const el = document.getElementById(id);
  if (el) el.value = value || "";
  return el;
}

function setAddressValue(address) {
  const el = document.getElementById(ADDRESS_INPUT_ID);
  if (!el) return;
  if (document.activeElement !== el) el.value = address || "";
}

function setModelBindingLabel(product, model, address) {
  if (product) PU.productShown = product;
  setSelectValue("product-select", PU.productShown);
  if (address !== undefined) setAddressValue(address);
  if (model) PU.modelBindingModelShown = model;
  renderAgentStatus();
}

function renderAgentStatus() {
  renderComposerIdentity();
  renderContextBar();
}

// The identity strip is a list of `.agent-entry` elements, one per agent model,
// so a page that configures several agents at once renders several entries and
// nothing here has to change. Today the server serves one agent, so the strip
// holds exactly one entry, and every lookup goes through the list rather than a
// fixed element id.
function agentEntries() {
  const holder = document.getElementById("composer-identity");
  return holder ? Array.from(holder.querySelectorAll(".agent-entry")) : [];
}

// An entry's key, not its position in the strip: removing one entry must not
// silently make the next entry inherit its binding.
function agentIndexOf(entry) {
  const raw = Number(entry.dataset.agentIndex);
  return Number.isInteger(raw) && raw >= 0 ? raw : 0;
}

// What an entry shows. The first entry is the binding in force and always reads
// it from PU, so a stale record can never shadow the live model; a further entry
// reads its own product and model from `PU.agentBindings`.
function agentBindingFor(index) {
  if (index > 0) {
    const extra = PU.agentBindings && PU.agentBindings[index];
    if (!extra) return null;
    return {
      product: extra.product || "",
      model: extra.model || "",
      prompt: Number(extra.prompt),
      window: Number(extra.context_window),
    };
  }
  return {
    product: PU.productShown || "",
    model: PU.modelBindingModelShown || "",
    prompt: PU.lastTurnPrompt,
    window: PU.sessionContextWindow,
  };
}

function renderComposerIdentity() {
  const entries = agentEntries();
  const first = agentBindingFor(0);
  if (first) {
    const assistantLabel = [first.model, first.product].filter(Boolean).join(" · ") || "Assistant";
    if (PU.composer.messagesEl) {
      for (const avatar of PU.composer.messagesEl.querySelectorAll(".msg.assistant > .msg-avatar")) {
        avatar.title = assistantLabel;
        avatar.setAttribute("aria-label", assistantLabel);
      }
    }
  }
  entries.forEach((entry) => {
    const binding = agentBindingFor(agentIndexOf(entry));
    if (!binding) return;
    const btn = entry.querySelector(".agent-open");
    const badge = entry.querySelector(".agent-badge");
    const hoverProduct = entry.querySelector(".agent-hover-product");
    const hoverModel = entry.querySelector(".agent-hover-model");
    const label = [binding.product, binding.model].filter(Boolean).join(" · ")
      || "Configure this model";
    if (btn) btn.setAttribute("aria-label", label);
    if (hoverProduct) hoverProduct.textContent = binding.product || "—";
    if (hoverModel) hoverModel.textContent = binding.model || "—";
    if (badge) {
      const hue = [...label].reduce((acc, ch) => (acc * 31 + ch.codePointAt(0)) % 360, 7);
      badge.style.background = binding.product || binding.model
        ? `hsl(${hue} 42% 52%)` : "var(--border)";
    }
  });
}

// Adds an identity entry for one more agent model. The markup is built here
// rather than duplicated in the page, so a caller that configures several agents
// asks for one entry per agent and every entry keeps the same tooltip and badge
// behaviour as the first.
function addAgentEntry(binding) {
  const holder = document.getElementById("composer-identity");
  if (!holder) return null;
  // The next free index, not the current count: an entry removed earlier must
  // not let a new one reuse its id and its `aria-describedby` target. Index 0
  // belongs to the binding in force, so an added entry always starts at 1.
  const taken = Array.from(holder.querySelectorAll(".agent-entry"), (el) => Number(el.dataset.agentIndex));
  const index = taken.length > 0 ? Math.max(...taken) + 1 : 1;
  const entry = document.createElement("div");
  entry.className = "agent-entry";
  entry.dataset.agentIndex = String(index);

  const btn = document.createElement("button");
  btn.type = "button";
  btn.className = "composer-btn agent-btn agent-open";
  btn.setAttribute("aria-label", "Model settings");
  btn.setAttribute("aria-describedby", `agent-hover-${index}`);
  btn.innerHTML = '<svg class="icon" viewBox="0 0 24 24" aria-hidden="true" focusable="false">'
    + '<circle cx="12" cy="8" r="4"/><path d="M4 21a8 8 0 0 1 16 0"/></svg>'
    + '<span class="agent-badge" aria-hidden="true"></span>';

  const hover = document.createElement("div");
  hover.className = "tip agent-hover";
  hover.id = `agent-hover-${index}`;
  hover.setAttribute("role", "tooltip");
  // The rows are the same term/value list a setting tip uses.
  hover.innerHTML = '<dl class="tip-rows">'
    + '<div class="agent-hover-row"><dt>Product</dt>'
    + '<dd class="agent-hover-product">\u2014</dd></div>'
    + '<div class="agent-hover-row"><dt>Model</dt>'
    + '<dd class="agent-hover-model">\u2014</dd></div>'
    + '<div class="agent-hover-row agent-hover-context" hidden><dt>Context</dt>'
    + '<dd class="agent-hover-context-value">\u2014</dd></div></dl>';

  entry.append(btn, hover);
  holder.appendChild(entry);

  if (!Array.isArray(PU.agentBindings)) PU.agentBindings = [];
  PU.agentBindings[index] = {
    product: (binding && binding.product) || "",
    model: (binding && binding.model) || "",
    prompt: binding ? Number(binding.prompt) : NaN,
    context_window: binding ? Number(binding.context_window) : NaN,
  };
  return entry;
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
  // The window ratio reads what the last request sent, the same figure the
  // backend's window notice uses; the billed prompt sum would overstate the
  // pressure on a turn with tool rounds.
  const sent = Number(payload.request_tokens);
  const prompt = Number.isFinite(sent) ? sent : Number(payload.prompt_tokens);
  if (!Number.isFinite(prompt)) {
    PU.lastTurnPrompt = null;
    renderAgentStatus();
    return;
  }
  PU.lastTurnPrompt = prompt;
  renderAgentStatus();
}

// The ratio is per agent model: each entry reads its own prompt and window, so a
// second entry does not inherit the first one's pressure.
function contextMeasure(binding) {
  const prompt = binding ? binding.prompt : PU.lastTurnPrompt;
  const window = binding ? binding.window : PU.sessionContextWindow;
  const ratio = Number.isFinite(prompt) && window ? Math.min(prompt / window, 1) : null;
  const percent = Number.isFinite(prompt) && window ? Math.round((prompt / window) * 100) : null;
  const level = ratio === null ? "" : (ratio > 0.85 ? "high" : (ratio > 0.6 ? "warn" : ""));
  const text = !Number.isFinite(prompt) ? ""
      : window ? `${prompt.toLocaleString()} / ${window.toLocaleString()} (${percent}%)`
      : `${prompt.toLocaleString()} tok`;
  return { prompt, window, ratio, percent, level, text };
}

function renderContextBar() {
  agentEntries().forEach((entry) => {
    const binding = agentBindingFor(agentIndexOf(entry));
    if (!binding) return;
    const measure = contextMeasure(binding);
    const agentBtn = entry.querySelector(".agent-open");
    if (agentBtn) {
      agentBtn.classList.toggle("warn", measure.level === "warn");
      agentBtn.classList.toggle("high", measure.level === "high");
      agentBtn.title = measure.text
          ? `Context ${measure.text} — last reply`
          : "How much context the last reply ran against";
    }
    const hoverContext = entry.querySelector(".agent-hover-context");
    const hoverContextValue = entry.querySelector(".agent-hover-context-value");
    if (hoverContext && hoverContextValue) {
      hoverContext.hidden = !measure.text;
      hoverContextValue.textContent = measure.text || "—";
    }
  });
}

// Tools that have settings on this page, by tool name. Every other tool is
// listed too, because a tool the agent can call deserves a row even when there
// is nothing to configure; the row says so rather than being left out.
const TOOL_SECTIONS = {
  transcribe: { section: "voice-input", label: "Voice input" },
  web_search: { section: "web-search", label: "Web search" },
};

function renderToolList(tools) {
  const list = document.getElementById("panel-tools");
  if (!list) return;
  list.replaceChildren();

  const entries = Array.isArray(tools)
    ? tools.map((tool) => (typeof tool === "string" ? { name: tool, description: "" } : tool))
    : [];
  const count = entries.length;
  const heading = document.getElementById(TOOLS_HEADING_ID);
  if (heading) heading.textContent = "Available tools";
  const note = document.getElementById("tools-note");
  if (note) note.textContent = count === 0
      ? "This conversation has no tools available."
      : "Hover a tool to read what it does. Items marked \"mcp\" come from an MCP server.";

  entries.forEach((tool, index) => {
    const name = String(tool.name || "");
    const li = document.createElement("li");
    const tipId = `tool-tip-${index}`;

    const main = document.createElement("div");
    main.className = "tool-main";

    const text = document.createElement("span");
    text.className = "tool-name";
    text.textContent = name;
    text.tabIndex = 0;
    text.setAttribute("aria-describedby", tipId);
    if (name.startsWith("mcp.")) {
      const src = document.createElement("span");
      src.className = "tool-src";
      src.textContent = "mcp";
      text.appendChild(src);
    }

    const setting = TOOL_SECTIONS[name];
    const state = document.createElement("span");
    state.className = "tool-state";
    if (setting) {
      const link = document.createElement("button");
      link.type = "button";
      link.className = "btn btn-sm";
      link.textContent = setting.label;
      link.addEventListener("click", () => {
        const target = document.getElementById(setting.section);
        if (target) target.scrollIntoView({ behavior: "smooth", block: "start" });
      });
      state.appendChild(link);
    } else {
      state.textContent = "No settings";
      state.classList.add("tool-state-none");
    }

    main.append(text, state);

    const tip = document.createElement("div");
    tip.className = "tip tool-tip";
    tip.id = tipId;
    tip.setAttribute("role", "tooltip");
    // A <p> keeps the description clear of the .tip p margin rule.
    const described = String(tool.description || "").trim();
    const gloss = document.createElement("p");
    gloss.className = "tip-help";
    gloss.textContent = described || "This tool registered no description.";
    tip.appendChild(gloss);
    tip.hidden = false;

    li.append(main, tip);
    list.appendChild(li);
  });
}
