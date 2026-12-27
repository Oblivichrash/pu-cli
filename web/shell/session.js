// SPDX-License-Identifier: GPL-3.0-only

"use strict";

async function refreshChainLength() {
  try {
    const history = (await fetchJson("/api/history")).messages;
    if (Array.isArray(history)) PU.chainLength = history.length;
  } catch (_) {}
}

function turnOf(el) {
  const turn = Number(el && el.dataset ? el.dataset.turn : NaN);
  return Number.isFinite(turn) && turn > 0 ? turn : 0;
}

async function loadHistory() {
  const gen = ++PU.loadHistGen;
  try {
    const history = (await fetchJson("/api/history")).messages;
    if (gen !== PU.loadHistGen) return;
    if (!Array.isArray(history)) return;
    PU.composer.messagesEl.replaceChildren();
    const turns = groupHistory(history);
    for (const turn of turns) {
      if (turn.role === "system") {
        createSystemMessage(turn.text);
      } else if (turn.role === "user") {
        createMessage("user", [{ id: newBlockId(BLOCK_TYPES.TEXT), kind: BLOCK_TYPES.TEXT, text: turn.text, children: [] }], turn.turn,
                      turn.text, undefined, turn.attachments, turn.timestamp);
      } else {
        createMessage("assistant", turn.blocks, undefined, undefined, turn.usage, undefined, turn.timestamp);
      }
    }
    PU.chainLength = history.length;
    const replies = turns.filter((turn) => turn.role === "assistant" && turn.usage);
    if (replies.length > 0) showUsage(replies[replies.length - 1].usage);
    renderAgentStatus();
    PU.historyLoaded = true;
  } catch (_) {
  }
}


async function loadSession() {
  try {
    const data = await fetchJson("/api/session");
    if (!data.success) return;
    const label = document.getElementById("server-current");
    if (label && data.server) label.textContent = data.server.name || "";
    setModelBindingLabel(data.product, data.model_binding_model, data.model_binding_address);
    setContextWindow(data.product, data.model_binding_model, data.context_window);
    renderToolList(data.tools);
    renderAgentStatus();
  } catch (_) {}
}

async function requestCatalogue(product, protocol) {
  if (!product) return null;
  const key = product + "\u0000" + protocol;
  if (!PU.modelCache) PU.modelCache = new Map();
  const cached = PU.modelCache.get(key);
  if (cached) return cached;
  if (!PU.cataloguePending) PU.cataloguePending = new Map();
  const inFlight = PU.cataloguePending.get(key);
  if (inFlight) return inFlight;
  const asked = (async () => {
    try {
      const reply = await fetchJson("/api/catalogue?product=" + encodeURIComponent(product) +
                                    "&protocol=" + encodeURIComponent(protocol));
      const models = (reply.models || []).map((m) => (typeof m === "string" ? {id: m} : m));
      const entry = { models, error: reply.error || "" };
      if (!entry.error) PU.modelCache.set(key, entry);
      settleCatalogue(key, entry.error || "");
      return entry;
    } catch (e) {
      console.error("loadModels error:", e);
      const error = String(e && e.body && e.body.error ? e.body.error
        : (e && e.message ? e.message : e));
      settleCatalogue(key, error);
      return { models: [], error };
    }
  })();
  PU.cataloguePending.set(key, asked);
  renderAgentStatus();
  return asked;
}

function settleCatalogue(key, error) {
  PU.cataloguePending.delete(key);
  if (!PU.catalogueFailed) PU.catalogueFailed = new Map();
  if (error) PU.catalogueFailed.set(key, error);
  else PU.catalogueFailed.delete(key);
  renderAgentStatus();
}

function offeredModel(entry) {
  const menu = document.getElementById("md-name");
  const typed = document.getElementById("md-typed");
  const held = PU.modelTyped ? (typed ? typed.value.trim() : "") : (menu ? menu.value : "");
  const { productSelect } = PU.composer;
  const listed = (name) => entry.models.some((m) => m.id === name);
  if (held && listed(held)) return held;
  if (PU.modelBindingModelShown && listed(PU.modelBindingModelShown)) return PU.modelBindingModelShown;
  if (productSelect && productSelect.value !== PU.productShown && entry.models.length > 0) {
    if (!PU.modelBindingModelShown || !listed(PU.modelBindingModelShown)) return entry.models[0].id;
  }
  return held || PU.modelBindingModelShown;
}

function modelQueryRoute(product) {
  const { protocolSelect } = PU.composer;
  if (protocolSelect && protocolSelect.value) return protocolSelect.value;
  return productDefaultProtocol(product);
}

async function loadModelsFor(product, protocol) {
  if (!product) return null;
  const route = protocol || productDefaultProtocol(product);
  const loadSeq = ++PU.modelLoadSeq;
  const { productSelect } = PU.composer;
  const shownAtStart = productSelect ? productSelect.value : PU.productShown;
  if (product === shownAtStart && route === modelQueryRoute(product)) {
    fillModelChoices([], PU.modelBindingModelShown || "", "", true);
  }
  const entry = await requestCatalogue(product, route);
  if (!entry) return null;
  pumpCatalogue();
  const shownProduct = productSelect ? productSelect.value : PU.productShown;
  if (product !== shownProduct) return entry;
  if (route !== modelQueryRoute(product)) return entry;
  if (loadSeq !== PU.modelLoadSeq) return entry;
  renderModels(entry.models, PU.modelBindingModelShown, entry.error);
  fillModelChoices(entry.models, offeredModel(entry), entry.error, false);
  return entry;
}

function pumpCatalogue() {
  const wanted = PU.catalogueWanted;
  if (!wanted || !wanted.product || !wanted.protocol) return;
  if (PU.cataloguePumped === wanted.product + "\u0000" + wanted.protocol) return;
  PU.cataloguePumped = wanted.product + "\u0000" + wanted.protocol;
  loadModelsFor(wanted.product, wanted.protocol);
}

async function loadEndpoints() {
  try {
    const [answer, catalogue] = await Promise.all([
      fetchJson("/api/model-binding"),
      fetchJson("/api/products"),
    ]);
    refreshAttachCapabilities();
    if (!answer.success) {
      setModelBindingError(answer.error || "The endpoint in force could not be read.");
      return;
    }
    const binding = answer.model_binding || {};
    const products = catalogue.success ? catalogue.products || [] : [];
    if (!catalogue.success) setModelBindingError(catalogue.error || "The product list could not be read.");
    if (catalogue.success && catalogue.default_protocols) {
      PU.productDefaultProtocols = catalogue.default_protocols;
    }
    if (catalogue.success && catalogue.routes) PU.productRoutes = catalogue.routes;
    PU.modelBindingParamsShown = {
      temperature: binding.temperature === undefined ? null : binding.temperature,
      max_tokens: binding.max_tokens === undefined ? null : binding.max_tokens,
      top_p: binding.top_p === undefined ? null : binding.top_p,
      frequency_penalty: binding.frequency_penalty === undefined ? null : binding.frequency_penalty,
      presence_penalty: binding.presence_penalty === undefined ? null : binding.presence_penalty,
      seed: binding.seed === undefined ? null : binding.seed,
      context_window: binding.context_window === undefined ? null : binding.context_window,
      reasoning_effort: binding.reasoning_effort === undefined ? "auto" : binding.reasoning_effort,
      reasoning_budget: binding.reasoning_budget === undefined ? null : binding.reasoning_budget,
    };

    renderModelBindingChoices(binding.product, products, binding.model, null, "", binding.address,
                         binding.protocol || "");
    renderAgentStatus();
    PU.catalogueWanted = { product: PU.productShown, protocol: PU.protocolShown };
    pumpCatalogue();
    if (typeof renderMicButton === "function") renderMicButton();
  } catch (e) {
    console.error("loadEndpoints error:", e);
    setModelBindingError(String(e && e.message ? e.message : e));
  }
}

function renderProducts(products, product) {
  const { productSelect } = PU.composer;
  if (!productSelect) return;
  const known = products || [];
  if (known.length === 0 && PU.productShown && productSelect.options.length <= 1) return;
  const drawn = Array.from(productSelect.options, (o) => o.value);
  if (known.length > 0 && (drawn.length !== known.length ||
      drawn.some((v, i) => v !== known[i]))) {
    productSelect.textContent = "";
    for (const name of known) productSelect.append(new Option(name, name));
  }
  if (product) PU.productShown = product;
  if (PU.productShown) productSelect.value = PU.productShown;
}

function renderModels(models, current, error) {
  if (current) PU.modelBindingModelShown = current;
  if (Array.isArray(models)) PU.modelsShown = models.slice();
  setModelBindingError(error || "");
}

function renderModelBindingChoices(product, products, model, models, modelError, address, protocol) {
  renderProducts(products, product);
  PU.protocolShown = protocol || "";
  PU.modelBindingProtocolShown = protocol || "";
  renderProtocolChoices(product, PU.protocolShown);
  if (model) PU.modelBindingModelShown = model;
  renderModels(models, model, modelError);
  setModelBindingLabel(product, null, address === undefined ? "" : address);
}

function productRoutes(product) {
  return (PU.productRoutes && PU.productRoutes[product]) || [];
}

function productDefaultProtocol(product) {
  if (PU.productDefaultProtocols && PU.productDefaultProtocols[product]) {
    return PU.productDefaultProtocols[product];
  }
  const routes = productRoutes(product);
  return routes.length > 0 ? routes[0].protocol : "";
}

function protocolNames(product) {
  return productRoutes(product).map((route) => route.protocol);
}

function routeAddress(product, protocol) {
  const routes = productRoutes(product);
  const route = routes.find((item) => item.protocol === protocol);
  if (route) return route.address || "";
  if (!protocol && routes.length > 0) return routes[0].address || "";
  return "";
}

function protocolSummary(route) {
  if (!route || !route.capabilities) return "";
  const c = route.capabilities;
  const parts = [];
  if (c.streaming) parts.push("streaming");
  if (c.tool_calls) parts.push("tools");
  if (c.image_input) parts.push("images");
  if (c.file_input) parts.push("files");
  if (c.structured_output) parts.push("structured output");
  if (c.server_state) parts.push("remote continuation");
  return parts.join(", ");
}

function renderProtocolChoices(product, protocol) {
  const field = document.getElementById("protocol-field");
  const { protocolSelect } = PU.composer;
  const routes = productRoutes(product);
  const protocols = protocolNames(product);
  if (!field || !protocolSelect) return;
  const drawn = Array.from(protocolSelect.options, (o) => o.value).join("\n");
  if (drawn !== protocols.join("\n")) {
    protocolSelect.textContent = "";
    for (const name of protocols) protocolSelect.append(new Option(name, name));
  }
  if (protocols.includes(protocol)) protocolSelect.value = protocol;
  else protocolSelect.value = protocols.length > 0 ? protocols[0] : "";

  const note = document.getElementById("protocol-note");
  if (note) {
    const route = routes.find((item) => item.protocol === protocolSelect.value);
    note.textContent = route ? protocolSummary(route) : "";
  }
}

function setVoiceError(message) {
  const el = document.getElementById("voice-error");
  if (!el) return;
  el.textContent = message || "";
  el.hidden = !message;
}

function setWebSearchError(message) {
  const el = document.getElementById("web-search-error");
  if (!el) return;
  el.textContent = message || "";
  el.hidden = !message;
}

async function loadWebSearch() {
  const data = await fetchJson("/api/web-search");
  const web = data.web_search || {};
  const address = document.getElementById("web-search-address");
  const path = document.getElementById("web-search-path");
  const apiKey = document.getElementById("web-search-api-key");
  const status = document.getElementById("web-search-status");
  if (address) address.value = web.address || "";
  if (path) path.value = web.path || "";
  if (apiKey) apiKey.value = web.api_key || "";
  if (status) {
    status.textContent = web.address && web.api_key
      ? "Configured"
      : "Not configured";
  }
}

async function saveWebSearch() {
  const payload = {
    address: fieldValue("web-search-address").trim(),
    path: fieldValue("web-search-path").trim(),
    api_key: fieldValue("web-search-api-key").trim(),
  };
  try {
    const data = await postJson("/api/web-search", payload);
    if (!data.success) {
      setWebSearchError(data.error || "The web search settings could not be saved");
      return false;
    }
    const web = data.web_search || {};
    const status = document.getElementById("web-search-status");
    if (status) {
      status.textContent = web.address && web.api_key
        ? "Configured"
        : "Not configured";
    }
    setWebSearchError("");
    return true;
  } catch (e) {
    setWebSearchError((e && e.body && e.body.error) || (e && e.message) || String(e));
    return false;
  }
}

async function loadTranscription() {
  const data = await fetchJson("/api/transcription");
  const voice = data.transcription || {};
  const address = document.getElementById("voice-address");
  const path = document.getElementById("voice-path");
  const model = document.getElementById("voice-model");
  const status = document.getElementById("voice-status");
  if (address) address.value = voice.address || "";
  if (path) path.value = voice.path || "";
  if (model) model.value = voice.model || "";
  if (status) {
    status.textContent = voice.available
      ? "Microphone shown in the composer"
      : "No dictation route for this binding";
  }
  PU.transcriptionAvailable = voice.available === true;
  if (typeof renderMicButton === "function") renderMicButton();
}

async function saveTranscription() {
  const payload = {
    address: fieldValue("voice-address").trim(),
    path: fieldValue("voice-path").trim(),
    model: fieldValue("voice-model").trim(),
  };
  try {
    const data = await postJson("/api/transcription", payload);
    if (!data.success) {
      setVoiceError(data.error || "The voice settings could not be saved");
      return false;
    }
    const voice = data.transcription || {};
    const status = document.getElementById("voice-status");
    if (status) {
      status.textContent = voice.available
        ? "Microphone shown in the composer"
        : "No dictation route for this binding";
    }
    PU.transcriptionAvailable = voice.available === true;
    if (typeof renderMicButton === "function") renderMicButton();
    setVoiceError("");
    return true;
  } catch (e) {
    setVoiceError((e && e.body && e.body.error) || (e && e.message) || String(e));
    return false;
  }
}

function setModelBindingError(message) {
  const el = document.getElementById("gw-error");
  if (!el) return;
  el.textContent = message || "";
  el.hidden = !message;
}

async function postEndpoint(payload, what) {
  try {
    const data = await postJson("/api/model-binding", payload);
    return data.success ? "" : data.error || what;
  } catch (e) {
    return (e && e.body && e.body.error) || `${what}: ${e.message}`;
  }
}

async function saveSettings() {
  const { productSelect, addressInput, protocolSelect } = PU.composer;
  const product = productSelect ? productSelect.value : "";
  if (!product) {
    setModelBindingError("Pick a product.");
    return false;
  }
  const protocol = protocolSelect ? protocolSelect.value : productDefaultProtocol(product);
  const address = addressInput ? addressInput.value.trim() : "";
  const menu = document.getElementById("md-name");
  const typed = document.getElementById("md-typed");
  const model = PU.modelTyped ? (typed ? typed.value.trim() : "") : (menu ? menu.value.trim() : "");
  if (!model) {
    modelError(PU.modelTyped
      ? "Name a model: this account's catalogue is empty, so nothing is listed to pick."
      : "Pick a model from the list.");
    return false;
  }
  const payload = { product, protocol, model, address };
  const numeric = {
    temperature: fieldValue("md-temperature").trim(),
    max_tokens: fieldValue("md-max-tokens").trim(),
    top_p: fieldValue("md-top-p").trim(),
    frequency_penalty: fieldValue("md-frequency-penalty").trim(),
    presence_penalty: fieldValue("md-presence-penalty").trim(),
    seed: fieldValue("md-seed").trim(),
    context_window: fieldValue("md-context-window").trim(),
  };
  for (const [key, text] of Object.entries(numeric)) {
    if (text === "") {
      payload[key] = key === "temperature" ? 0.7 : null;
      continue;
    }
    const value = Number(text);
    if (!Number.isFinite(value)) {
      setModelBindingError(`${key} must be a number.`);
      return false;
    }
    payload[key] = value;
  }
  const effort = document.getElementById("md-reasoning-effort");
  if (effort && !effort.parentElement.hidden) {
    payload.reasoning_effort = effort.value === "auto" ? null : effort.value;
  }
  const budget = document.getElementById("md-reasoning-budget");
  if (budget && !budget.parentElement.hidden) {
    const text = budget.value.trim();
    payload.reasoning_budget = text === "" ? null : Number(text);
    if (text !== "" && (!Number.isFinite(payload.reasoning_budget) || payload.reasoning_budget <= 0)) {
      setModelBindingError("reasoning_budget must be a positive number.");
      return false;
    }
  }
  let failure = await postEndpoint(payload, "The settings could not be saved");
  if (failure) {
    setModelBindingError(failure);
    return false;
  }
  await loadEndpoints();
  await loadSession();
  setModelBindingError("");
  return true;
}
