// SPDX-License-Identifier: GPL-3.0-only

"use strict";

// Hover detail for a setting. The page itself shows only what can be typed, so
// the tip carries everything else: the setting's own gloss, where the value
// comes from, what is in force right now, and whether a session override
// outranks the file. It is a note beside the control, never a row of its own.

// Rows: [[term, value], ...]. A value may be a Node instead of a string.
// A Node can only live in one place, so every call must build its own rows:
// passing the same array to two settings moves the nodes out of the first.
function setFieldTip(id, rows) {
  const tip = document.getElementById(`${id}-tip`);
  if (!tip) return;
  // The gloss is authored in the markup and stays; only the rows are rebuilt.
  for (const old of tip.querySelectorAll(".tip-rows")) old.remove();
  tip.hidden = false;
  if (!rows || rows.length === 0) return;
  const list = document.createElement("dl");
  list.className = "tip-rows";
  for (const [term, value] of rows) {
    const dt = document.createElement("dt");
    dt.textContent = term;
    const dd = document.createElement("dd");
    if (value instanceof Node) dd.appendChild(value);
    else dd.textContent = value === null || value === undefined ? "—" : String(value);
    list.append(dt, dd);
  }
  tip.appendChild(list);
  tip.hidden = false;
}

function tipDim(text) {
  const span = document.createElement("span");
  span.className = "tip-dim";
  span.textContent = text;
  return span;
}

// Capability flags are booleans on the route: list the ones that are on, and
// say so plainly when the route published none rather than showing a blank.
function capabilityWords(caps) {
  if (!caps) return [];
  const names = [
    ["streaming", "streaming replies"],
    ["tool_calls", "tool calls"],
    ["image_input", "image input"],
    ["file_input", "file input"],
    ["structured_output", "structured output"],
    ["reasoning", "reasoning"],
    ["usage", "usage reporting"],
    ["server_state", "remote continuation"],
  ];
  return names.filter(([key]) => caps[key] === true).map(([, label]) => label);
}

function selectedRoute() {
  const product = (PU.composer.productSelect ? PU.composer.productSelect.value : "") || PU.productShown;
  const protocol = (PU.composer.protocolSelect ? PU.composer.protocolSelect.value : "")
    || productDefaultProtocol(product);
  return productRoutes(product).find((item) => item.protocol === protocol) || null;
}

function selectedModelEntry() {
  const product = (PU.composer.productSelect ? PU.composer.productSelect.value : "") || PU.productShown;
  const route = modelQueryRoute(product);
  const catalogue = modelCatalogueFor(product, route);
  if (!catalogue) return null;
  const menu = document.getElementById("md-name");
  const typed = document.getElementById("md-typed");
  const model = PU.modelTyped ? (typed ? typed.value.trim() : "")
    : (menu ? menu.value : PU.modelBindingModelShown);
  if (!model) return null;
  return catalogue.models.find((item) => item.id === model) || null;
}

function renderRouteFacts() {
  const route = selectedRoute();
  const file = () => [["source", tipDim("/api/products")]];
  if (!route) {
    setFieldTip("product-select", file());
    setFieldTip("protocol-select", file());
    setFieldTip("model-binding-address", [["source", tipDim("agents.json")]]);
    return;
  }
  const control = route.reasoning_control;
  const words = capabilityWords(route.capabilities);
  const efforts = Array.isArray(route.efforts) ? route.efforts : [];
  const product = (PU.composer.productSelect ? PU.composer.productSelect.value : "") || PU.productShown;

  setFieldTip("product-select", file().concat([
    ["in force", PU.productShown || "—"],
    ["routes", productRoutes(product).map((item) => item.protocol).join(", ") || "—"],
  ]));

  setFieldTip("protocol-select", file().concat([
    ["in force", PU.protocolShown || "—"],
    ["reasoning", control === "effort" ? "chosen by effort level"
      : control === "budget" ? "chosen by token budget"
      : "not controlled by this route"],
    ["can do", words.length > 0 ? words.join(", ")
      : tipDim("this route published no capability flags")],
  ].concat(control === "effort" && efforts.length > 0
    ? [["effort levels", efforts.join(", ")]] : [])));

  const address = document.getElementById("model-binding-address");
  setFieldTip("model-binding-address", [
    ["source", tipDim("agents.json")],
    ["in force", route.address || tipDim("empty — the product default is used")],
    ["typed", address && address.value.trim() ? address.value.trim() : tipDim("empty")],
  ]);
}

function renderModelFacts() {
  const source = () => [["source", tipDim("/api/catalogue")]];
  if (PU.modelTyped) {
    setFieldTip("md-name", source());
    setFieldTip("md-typed", source().concat([
      ["in force", PU.modelBindingModelShown || "—"],
      ["known as", tipDim("no catalogue entry for this name")],
    ]));
    return;
  }
  const entry = selectedModelEntry();
  if (!entry) {
    setFieldTip("md-name", source());
    setFieldTip("md-typed", source());
    return;
  }
  const caps = entry.capabilities || {};
  const rows = source().concat([["in force", PU.modelBindingModelShown || "—"]]);
  if (entry.label && entry.label !== entry.id) rows.push(["label", entry.label]);
  if (entry.summary) rows.push(["summary", entry.summary]);
  rows.push(["context", Number.isFinite(Number(caps.max_input_tokens)) && Number(caps.max_input_tokens) > 0
    ? `${Number(caps.max_input_tokens).toLocaleString()} tokens`
    : tipDim("not published")]);
  const modalities = caps.modalities && Array.isArray(caps.modalities.input)
    ? caps.modalities.input : [];
  rows.push(["reads", modalities.length > 0 ? modalities.join(", ") : tipDim("not published")]);
  const yesNo = (value) => (value === true ? "yes" : value === false ? "no" : tipDim("not published"));
  rows.push(["tools", yesNo(caps.tools)]);
  rows.push(["structured output", yesNo(caps.structured_output)]);
  if (caps.reasoning) {
    const efforts = Array.isArray(caps.efforts) ? caps.efforts : [];
    rows.push(["reasoning", efforts.length > 0 ? efforts.join(", ")
      : (caps.only_reasoning ? "always on" : "yes")]);
    if (caps.default_effort) rows.push(["default effort", caps.default_effort]);
    rows.push(["can be turned off", caps.can_disable_reasoning ? "yes" : "no"]);
  } else {
    rows.push(["reasoning", "not offered"]);
  }
  if (caps.credits) rows.push(["credits", String(caps.credits)]);
  // Each setting gets its own nodes; the same rows cannot be shared twice.
  const build = () => rows.map(([term, value]) => [term,
    value instanceof Node ? value.cloneNode(true) : value]);
  setFieldTip("md-name", build());
  setFieldTip("md-typed", build());
}

// One tip per parameter, so hovering a setting answers "where does this come
// from, what is in force, and is a session override outranking the file".
function renderBindingFacts() {
  const shown = PU.modelBindingParamsShown || {};
  const override = PU.sessionOverrides || {};

  const window = PU.sessionContextWindow;
  const typedWindow = shown.context_window;
  const typed = typedWindow === null || typedWindow === undefined || typedWindow === ""
    ? tipDim("empty") : String(typedWindow);
  setFieldTip("md-context-window", [
    ["source", tipDim(PU.contextWindowSource === "agents.json" ? "agents.json"
      : (PU.contextWindowSource === "catalogue" ? "catalogue" : "fallback: 8192"))],
    ["in force", Number.isFinite(Number(window)) && Number(window) > 0
      ? `${Number(window).toLocaleString()} tokens` : tipDim("not known yet")],
    ["typed", typed],
  ]);

  const number = (value, unit) => (value === null || value === undefined || value === ""
    ? tipDim("not set") : `${value}${unit || ""}`);
  const simple = (id, key, unit) => setFieldTip(id, [
    ["source", tipDim("agents.json")],
    ["in force", number(shown[key], unit)],
  ]);
  simple("md-temperature", "temperature");
  simple("md-max-tokens", "max_tokens", " tokens");
  simple("md-top-p", "top_p");
  simple("md-frequency-penalty", "frequency_penalty");
  simple("md-presence-penalty", "presence_penalty");
  simple("md-seed", "seed");

  setFieldTip("md-reasoning-effort", [
    ["source", tipDim("the route's levels, or the model's own")],
    ["in force", shown.reasoning_effort || "auto"],
    ["override", override.reasoning_effort !== undefined
      ? `session override = ${override.reasoning_effort}`
      : tipDim("none — agents.json is in force")],
  ]);
  setFieldTip("md-reasoning-budget", [
    ["source", tipDim("the route, when it uses a budget")],
    ["in force", number(shown.reasoning_budget, " tokens")],
    ["override", override.reasoning_budget !== undefined
      ? `session override = ${override.reasoning_budget}`
      : tipDim("none — agents.json is in force")],
  ]);
}

function renderVoiceFacts(voice) {
  if (!voice) return;
  const state = voice.available
    ? "available — the microphone button is in the composer"
    : "unavailable — no address and path resolve for this model";
  const source = () => [["source", tipDim("agents.json")]];
  setFieldTip("voice-address", source().concat([
    ["in force", voice.address || tipDim("empty — the chat address is used")],
    ["state", state],
  ]));
  setFieldTip("voice-path", source().concat([
    ["in force", voice.path || tipDim("empty — the product route is used")],
    ["state", state],
  ]));
  setFieldTip("voice-model", source().concat([
    ["in force", voice.model || tipDim("empty — the chat model is used")],
    ["state", state],
  ]));
}

function renderWebSearchFacts(web) {
  if (!web) return;
  const state = web.address && web.api_key
    ? "configured — the web_search tool can reach an endpoint"
    : "not configured — set an address and a key";
  const source = () => [["source", tipDim("agents.json")]];
  setFieldTip("web-search-address", source().concat([
    ["in force", web.address || tipDim("not set")],
    ["state", state],
  ]));
  setFieldTip("web-search-path", source().concat([
    ["in force", web.path || tipDim("not set")],
    ["state", state],
  ]));
  setFieldTip("web-search-api-key", source().concat([
    ["in force", web.api_key ? tipDim("set") : tipDim("not set")],
    ["state", state],
  ]));
}

function renderAllFacts() {
  renderRouteFacts();
  renderModelFacts();
  renderBindingFacts();
}
