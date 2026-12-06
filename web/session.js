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
    for (const turn of groupHistory(history)) {
      if (turn.role === "system") {
        createSystemMessage(turn.text);
      } else if (turn.role === "user") {
        createMessage("user", [{ type: BLOCK_TYPES.TEXT, content: turn.text }], turn.turn,
                      turn.text, undefined, turn.attachments);
      } else {
        createMessage("assistant", turn.blocks, undefined, undefined, turn.usage);
      }
    }
    PU.chainLength = history.length;
    const replies = groupHistory(history).filter((turn) => turn.role === "assistant" && turn.usage);
    if (replies.length > 0) showUsage(replies[replies.length - 1].usage);
  } catch (_) {
  }
}


function settingValue(name) {
  const entry = (PU.composer.settings || []).find((e) => e.name === name);
  return entry ? entry.value : null;
}

function describeSetting(entry) {
  const shown = entry.value === null || entry.value === undefined ? "—" : String(entry.value);
  return entry.source === "session" ? `${shown} (this session)` : `${shown} (from the agent)`;
}

function settingControl(entry) {
  let control;
  if (entry.type === "enum" && entry.name === "thinking") {
    control = document.createElement("select");
    for (const level of ["auto", "none", "minimal", "low", "medium", "high", "xhigh", "max", "ultra"]) {
      const option = document.createElement("option");
      option.value = level;
      option.textContent = level;
      control.appendChild(option);
    }
    control.value = entry.value === null || entry.value === undefined ? "auto" : String(entry.value);
  } else {
    control = document.createElement("input");
    control.type = "number";
    control.step = entry.type === "float" ? "0.1" : "1";
    control.value = entry.value === null || entry.value === undefined ? "" : String(entry.value);
    control.placeholder = entry.agent_value === null || entry.agent_value === undefined
        ? "none" : String(entry.agent_value);
  }
  control.dataset.setting = entry.name;
  control.title = describeSetting(entry);
  control.disabled = PU.isStreaming;
  control.addEventListener("change", () => setSetting(entry.name, control));
  return control;
}

function renderSettings(settings) {
  PU.composer.settings = Array.isArray(settings) ? settings : [];
  const rows = PU.composer.settingsRows;
  if (!rows) return;
  rows.replaceChildren();
  const modelOwned = new Set(["temperature", "max_tokens", "thinking"]);
  for (const entry of PU.composer.settings) {
    if (modelOwned.has(entry.name)) continue;
    const row = document.createElement("label");
    row.className = "field";
    const label = document.createElement("span");
    label.textContent = entry.name.replace(/_/g, " ");
    row.appendChild(label);
    row.appendChild(settingControl(entry));
    rows.appendChild(row);
  }
  renderStatusBar();
}

async function setSetting(name, control) {
  let value = control.value;
  if (control.type === "number") {
    value = control.value.trim() === "" ? null : Number(control.value);
  }
  try {
    const data = await postJson("/api/settings", { name, value });
    if (!data.success) {
      showNotice(`Setting ${name} was refused: ${data.error || "unknown error"}`);
      return;
    }
    renderSettings(data.settings);
    renderUsageTotal(data.usage_total);
  } catch (e) {
    showNotice(`Setting ${name} could not be set: ${e.message}`);
  }
}

async function resetSettings() {
  try {
    const data = await postJson("/api/settings/reset", {});
    if (!data.success) {
      showNotice(`Settings could not be reset: ${data.error || "unknown error"}`);
      return;
    }
    renderSettings(data.settings);
  } catch (e) {
    showNotice(`Settings could not be reset: ${e.message}`);
  }
}

async function loadSession() {
  try {
    const data = await fetchJson("/api/session");
    if (!data.success) return;
    if (data.server) setSelf({ name: data.server.name });
    renderServers();
    setEndpointLabel(data.vendor, data.endpoint_model, data.endpoint_address);
    setContextWindow(data.vendor, data.endpoint_model, data.context_window);
    renderContextBar();
    renderSettings(data.settings);
    renderUsageTotal(data.usage_total);
    renderToolList(data.tools);
    renderStatusBar();
  } catch (_) {}
}

async function requestCatalogue(vendor, protocol) {
  if (!vendor) return null;
  const key = vendor + "\u0000" + protocol;
  if (!PU.modelCache) PU.modelCache = new Map();
  const cached = PU.modelCache.get(key);
  if (cached) return cached;
  if (!PU.cataloguePending) PU.cataloguePending = new Map();
  const inFlight = PU.cataloguePending.get(key);
  if (inFlight) return inFlight;
  const asked = (async () => {
    try {
      const reply = await fetchJson("/api/catalogue?vendor=" + encodeURIComponent(vendor) +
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
  renderStatusTitles();
  return asked;
}

function settleCatalogue(key, error) {
  PU.cataloguePending.delete(key);
  if (!PU.catalogueFailed) PU.catalogueFailed = new Map();
  if (error) PU.catalogueFailed.set(key, error);
  else PU.catalogueFailed.delete(key);
  renderStatusTitles();
}

function offeredModel(entry) {
  const menu = document.getElementById("md-name");
  const typed = document.getElementById("md-typed");
  const held = PU.modelTyped ? (typed ? typed.value.trim() : "") : (menu ? menu.value : "");
  const { vendorSelect } = PU.composer;
  const listed = (name) => entry.models.some((m) => m.id === name);
  if (held && listed(held)) return held;
  if (PU.endpointModelShown && listed(PU.endpointModelShown)) return PU.endpointModelShown;
  if (vendorSelect && vendorSelect.value !== PU.vendorShown && entry.models.length > 0) {
    if (!PU.endpointModelShown || !listed(PU.endpointModelShown)) return entry.models[0].id;
  }
  return held || PU.endpointModelShown;
}

function modelQueryRoute(vendor) {
  const { protocolSelect } = PU.composer;
  const protocolField = document.getElementById("protocol-field");
  if (protocolSelect && protocolField && !protocolField.hidden && protocolSelect.value) {
    return protocolSelect.value;
  }
  return vendorDefaultProtocol(vendor);
}

async function loadModelsFor(vendor, protocol) {
  if (!vendor) return null;
  const route = protocol || vendorDefaultProtocol(vendor);
  const entry = await requestCatalogue(vendor, route);
  if (!entry) return null;
  pumpCatalogue();
  const { vendorSelect } = PU.composer;
  const shownVendor = vendorSelect ? vendorSelect.value : PU.vendorShown;
  if (vendor !== shownVendor) return entry;
  if (route !== modelQueryRoute(vendor)) return entry;
  renderModels(entry.models, PU.endpointModelShown, entry.error);
  fillModelChoices(entry.models, offeredModel(entry), entry.error);
  return entry;
}

function pumpCatalogue() {
  const wanted = PU.catalogueWanted;
  if (!wanted || !wanted.vendor || !wanted.protocol) return;
  if (PU.cataloguePumped === wanted.vendor + "\u0000" + wanted.protocol) return;
  PU.cataloguePumped = wanted.vendor + "\u0000" + wanted.protocol;
  loadModelsFor(wanted.vendor, wanted.protocol);
}

async function loadEndpoints() {
  try {
    const [answer, catalogue] = await Promise.all([
      fetchJson("/api/endpoint"),
      fetchJson("/api/vendors"),
    ]);
    refreshAttachCapabilities();
    if (!answer.success) {
      setEndpointError(answer.error || "The endpoint in force could not be read.");
      return;
    }
    const endpoint = answer.endpoint || {};
    const vendors = catalogue.success ? catalogue.vendors || [] : [];
    if (!catalogue.success) setEndpointError(catalogue.error || "The vendor list could not be read.");
    if (catalogue.success && catalogue.default_protocols) {
      PU.vendorDefaultProtocols = catalogue.default_protocols;
    }
    if (catalogue.success && catalogue.routes) PU.vendorRoutes = catalogue.routes;
    PU.endpointParamsShown = {
      temperature: endpoint.temperature === undefined ? null : endpoint.temperature,
      max_tokens: endpoint.max_tokens === undefined ? null : endpoint.max_tokens,
      top_p: endpoint.top_p === undefined ? null : endpoint.top_p,
      seed: endpoint.seed === undefined ? null : endpoint.seed,
      context_window: endpoint.context_window === undefined ? null : endpoint.context_window,
      thinking: endpoint.thinking === undefined ? "auto" : endpoint.thinking,
    };
    renderEndpointChoices(endpoint.vendor, vendors, endpoint.model, null, "", endpoint.address,
                         endpoint.protocol || "");
    renderStatusTitles();
    PU.catalogueWanted = { vendor: PU.vendorShown, protocol: PU.protocolShown };
    pumpCatalogue();
  } catch (e) {
    console.error("loadEndpoints error:", e);
    setEndpointError(String(e && e.message ? e.message : e));
  }
}

function renderVendors(vendors, vendor) {
  const { vendorSelect } = PU.composer;
  if (!vendorSelect) return;
  const known = vendors || [];
  if (known.length === 0 && PU.vendorShown && vendorSelect.options.length <= 1) return;
  const drawn = Array.from(vendorSelect.options, (o) => o.value);
  if (known.length > 0 && (drawn.length !== known.length ||
      drawn.some((v, i) => v !== known[i]))) {
    vendorSelect.textContent = "";
    for (const name of known) vendorSelect.append(new Option(name, name));
  }
  if (vendor) PU.vendorShown = vendor;
  if (PU.vendorShown) vendorSelect.value = PU.vendorShown;
}

function renderModels(models, current, error) {
  if (current) PU.endpointModelShown = current;
  if (Array.isArray(models)) PU.modelsShown = models.slice();
  setEndpointError(error || "");
}

function renderEndpointChoices(vendor, vendors, model, models, modelError, address, protocol) {
  renderVendors(vendors, vendor);
  PU.protocolShown = protocol || "";
  PU.endpointProtocolShown = protocol || "";
  renderProtocolChoices(vendor, PU.protocolShown);
  if (model) PU.endpointModelShown = model;
  renderModels(models, model, modelError);
  setEndpointLabel(vendor, null, address === undefined ? "" : address);
}

function vendorRoutes(vendor) {
  return (PU.vendorRoutes && PU.vendorRoutes[vendor]) || [];
}

function vendorDefaultProtocol(vendor) {
  if (PU.vendorDefaultProtocols && PU.vendorDefaultProtocols[vendor]) {
    return PU.vendorDefaultProtocols[vendor];
  }
  const routes = vendorRoutes(vendor);
  return routes.length > 0 ? routes[0].protocol : "";
}

function protocolNames(vendor) {
  return vendorRoutes(vendor).map((route) => route.protocol);
}

function routeAddress(vendor, protocol) {
  const routes = vendorRoutes(vendor);
  const route = routes.find((item) => item.protocol === protocol);
  if (route) return route.address || "";
  if (!protocol && routes.length > 0) return routes[0].address || "";
  return "";
}

function protocolSummary(route) {
  if (!route || !route.capabilities) return "";
  const c = route.capabilities;
  const parts = [];
  if (c.structured_output) parts.push("structured output");
  if (c.file_input) parts.push("files");
  if (c.image_input) parts.push("images");
  if (c.tool_calls) parts.push("tools");
  if (c.server_state) parts.push("remote continuation");
  return parts.join(", ");
}

function renderProtocolChoices(vendor, protocol) {
  const field = document.getElementById("protocol-field");
  const { protocolSelect } = PU.composer;
  const routes = vendorRoutes(vendor);
  const protocols = protocolNames(vendor);
  if (!field || !protocolSelect) return;
  field.hidden = protocols.length <= 1;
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

function setEndpointError(message) {
  const el = document.getElementById("gw-error");
  if (!el) return;
  el.textContent = message || "";
  el.hidden = !message;
}

async function postEndpoint(payload, what) {
  try {
    const data = await postJson("/api/endpoint", payload);
    return data.success ? "" : data.error || what;
  } catch (e) {
    return (e && e.body && e.body.error) || `${what}: ${e.message}`;
  }
}

async function chooseEndpoint(vendor, model, address, protocol) {
  if (!vendor) return;
  const sent = vendor;
  const route = protocol || vendorDefaultProtocol(sent);
  const entry = await loadModelsFor(sent, route);
  const leaving = Boolean(PU.vendorShown) && sent !== PU.vendorShown;
  let chosen = (model || "").trim();
  if (entry && !entry.error && entry.models.length > 0) {
    const ids = entry.models.map((m) => m.id);
    if (!ids.includes(chosen)) chosen = ids[0];
  } else if (leaving) {
    chosen = "";
  } else {
    chosen = chosen || PU.endpointModelShown || "";
  }
  if (!chosen) {
    if (!leaving) {
      setEndpointError("Pick a model for this vendor.");
    } else if (entry && entry.error) {
      setEndpointError(`The catalogue for '${sent}' could not be read (${entry.error}), and the` +
          ` model in force, '${PU.endpointModelShown || ""}', belongs to ${PU.vendorShown}.` +
          ` Nothing was switched; correct the address or pick a vendor this machine can reach.`);
    } else {
      setEndpointError(`The catalogue for '${sent}' answered with no models, and the model in` +
          ` force, '${PU.endpointModelShown || ""}', belongs to ${PU.vendorShown}. Nothing was switched.`);
    }
    return false;
  }
  const payload = { vendor: sent, protocol: route, model: chosen, address: address ?? "" };
  let failure = await postEndpoint(payload, "The endpoint could not be changed");
  if (failure) {
    setEndpointError(failure);
    return false;
  }
  await loadEndpoints();
  setEndpointError("");
  return true;
}

async function saveSettings() {
  const { vendorSelect, addressInput, protocolSelect } = PU.composer;
  const vendor = vendorSelect ? vendorSelect.value : "";
  if (!vendor) {
    setEndpointError("Pick a vendor.");
    return false;
  }
  const protocol = protocolSelect && !document.getElementById("protocol-field").hidden
    ? protocolSelect.value : vendorDefaultProtocol(vendor);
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
  const payload = { vendor, protocol, model, address };
  const numeric = {
    temperature: fieldValue("md-temperature").trim(),
    max_tokens: fieldValue("md-max-tokens").trim(),
    top_p: fieldValue("md-top-p").trim(),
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
      setEndpointError(`${key} must be a number.`);
      return false;
    }
    payload[key] = value;
  }
  const thinking = document.getElementById("md-thinking");
  if (thinking) {
    payload.thinking = thinking.value === "auto" ? null : thinking.value;
  }
  let failure = await postEndpoint(payload, "The settings could not be saved");
  if (failure) {
    setEndpointError(failure);
    return false;
  }
  await loadEndpoints();
  await loadSession();
  setEndpointError("");
  return true;
}
