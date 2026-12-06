// SPDX-License-Identifier: GPL-3.0-only
// Everything the page learns from the server: the session it is attached to, the replies
// it replays into the transcript, and the two controls that change it.

"use strict";

// The store is the authority on the chain's length, so it is read back after every run. The
// spend figure needs no part in this: a finished turn carries its own total, so the frame
// updates it without a second ask.
async function refreshChainLength() {
  try {
    const history = (await fetchJson("/api/history")).messages;
    if (Array.isArray(history)) PU.chainLength = history.length;
  } catch (_) {}
}

// The turn a bubble stands for. A user message carries its number on the element because the
// menu and the edit both need it; a number the page cannot read is no turn, and a rewind needs a
// real one. This is read from the element rather than from the view's position in the list: a
// transcript that has been stepped back holds bubbles the store no longer counts.
function turnOf(el) {
  const turn = Number(el && el.dataset ? el.dataset.turn : NaN);
  return Number.isFinite(turn) && turn > 0 ? turn : 0;
}

async function loadHistory() {
  // Appending a second copy of the chain into a list another run is filling is what drew every
  // turn twice. A run counts itself and only the last one draws: a run a later one overtook is
  // read from a store the later one is about to describe again, so its answer is dropped.
  const gen = ++PU.loadHistGen;
  try {
    const history = (await fetchJson("/api/history")).messages;
    if (gen !== PU.loadHistGen) return;
    if (!Array.isArray(history)) return;
    // A tool-using turn is several messages; drawing each alone would show another chat.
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
    // The bar describes the last reply, and a reload has no stream to learn it from: the stored
    // turn carries the same figure the socket would have sent.
    const replies = groupHistory(history).filter((turn) => turn.role === "assistant" && turn.usage);
    if (replies.length > 0) showUsage(replies[replies.length - 1].usage);
  } catch (_) {
  }
}

// --- Settings ---------------------------------------------------------------------------
//
// Every setting the server knows arrives in one list: `{name, type, value, source, agent_value}`.
// `source` says whether the value in force is this session's choice or the agent's own. One
// renderer draws all of them, so a setting added on the server needs no change here.

function settingValue(name) {
  const entry = (PU.composer.settings || []).find((e) => e.name === name);
  return entry ? entry.value : null;
}

// "high (this session)" or "0.7 (from the agent)". The parenthetical is the part that says
// whether a reset would change anything.
function describeSetting(entry) {
  const shown = entry.value === null || entry.value === undefined ? "—" : String(entry.value);
  return entry.source === "session" ? `${shown} (this session)` : `${shown} (from the agent)`;
}

function settingControl(entry) {
  let control;
  if (entry.type === "enum" && entry.name === "thinking") {
    // The levels are a closed set the server validates; the list is the page's copy of it.
    control = document.createElement("select");
    for (const level of ["auto", "none", "low", "medium", "high"]) {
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
    // An empty box means "the agent's number", which is what clearing the override does.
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
  const host = PU.composer.settingsRows;
  if (!host) return;
  host.replaceChildren();
  // The settings a model form owns are not drawn here. `temperature`, `max_tokens` and `thinking`
  // are properties of the model -- the same values the model's own form writes -- so a second
  // editable copy in this sheet would be two boxes for one value, and a reader who changed one
  // would find the other disagreeing. They stay in the list so the model form can read the value
  // in force; only the row is withheld.
  const modelOwned = new Set(["temperature", "max_tokens", "thinking"]);
  for (const entry of PU.composer.settings) {
    if (modelOwned.has(entry.name)) continue;
    const row = document.createElement("label");
    row.className = "field";
    const label = document.createElement("span");
    label.textContent = entry.name.replace(/_/g, " ");
    row.appendChild(label);
    row.appendChild(settingControl(entry));
    host.appendChild(row);
  }
  renderStatusBar();
}

async function setSetting(name, control) {
  // An empty number box is a cleared override, not a zero: the server reads null that way.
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
    // The server that answered says what it is called and which port it answered on. That is the
    // page's own identity, so a switch ends here: the label is corrected from the server the page
    // actually reached rather than from the entry it asked for.
    if (data.server) setSelf({ name: data.server.name });
    renderServers();
    setEndpointLabel(data.vendor, data.endpoint_model, data.endpoint_host);
    // The window belongs to the model rather than to the vendor, so it is filed under both and
    // drawn here: a trial of a turn may already have been drawn against no window, and a switch
    // to a model that states one has to fill the bar without waiting for the next turn.
    setContextWindow(data.vendor, data.endpoint_model, data.context_window);
    renderContextBar();
    renderSettings(data.settings);
    renderUsageTotal(data.usage_total);
    renderToolList(data.tools);
    renderStatusBar();
  } catch (_) {}
}

// Which endpoint answers is the part of this page a reader can still change: the agent is fixed
// by its file, but the vendor and the model under it are a choice. What one vendor serves is
// asked when its menu is opened, because the catalogue belongs to the vendor; one that cannot
// be asked answers with nothing and a reason, and the model in force is left as typed text.
//
// The answer is the whole entry rather than the list, because the two ways of having no list are
// not the same fact: a vendor that says it has no models is answering, and a vendor that could
// not be reached is not. A caller choosing a model has to tell them apart -- one means there is
// nothing to pick, the other means nobody knows what there is -- and a bare `[]` would say both.
async function loadModelsFor(vendor, protocol) {
  if (!vendor) return null;
  const sent = vendor;
  const route = protocol || vendorDefaultProtocol(sent);
  const cacheKey = sent + "\u0000" + route;
  let entry = PU.modelCache && PU.modelCache.get(cacheKey);
  if (!entry) {
    let reply;
    try {
      const query = "/api/catalogue?vendor=" + encodeURIComponent(sent) +
          "&protocol=" + encodeURIComponent(route);
      reply = await fetchJson(query);
    } catch (e) {
      console.error("loadModels error:", e);
      return { models: [], error: String(e && e.message ? e.message : e) };
    }
    const models = (reply.models || []).map((m) => (typeof m === "string" ? {id: m} : m));
    entry = { models, error: reply.error || "" };
    if (!PU.modelCache) PU.modelCache = new Map();
    if (!entry.error) PU.modelCache.set(cacheKey, entry);
  }
  const { vendorSelect, protocolSelect } = PU.composer;
  const protocolField = document.getElementById("protocol-field");
  const effective = protocolSelect && protocolField && !protocolField.hidden
    ? protocolSelect.value : vendorDefaultProtocol(sent);
  const lookingAt = vendorSelect && sent === vendorSelect.value && route === effective;
  if (lookingAt) {
    renderModels(entry.models, PU.endpointModelShown, entry.error);
    const menu = document.getElementById("md-name");
    const typed = document.getElementById("md-typed");
    const held = PU.modelTyped ? (typed ? typed.value.trim() : "") : (menu ? menu.value : "");
    const listed = (name) => entry.models.some((m) => m.id === name);
    let current = held && listed(held) ? held : PU.endpointModelShown;
    if (!current || (vendorSelect.value !== PU.vendorShown && !listed(current))) {
      current = entry.models.length > 0 ? entry.models[0].id : "";
    }
    if (!current && vendorSelect.value === PU.vendorShown && PU.modelTyped) {
      current = held || PU.endpointModelShown;
    }
    fillModelChoices(entry.models, current, entry.error);
  }
  return entry;
}

// What the agent speaks through now, and -- from its own address -- every vendor this build
// carries. The two are read together because the menu is drawn from both at once, and neither
// answer depends on the other.
async function loadEndpoints() {
  try {
    const [answer, catalogue] = await Promise.all([
      fetchJson("/api/endpoint"),
      fetchJson("/api/vendors"),
    ]);
    // Asked beside the endpoint because it is a fact about the endpoint in force: a switch to a
    // vendor that carries no document takes `file` off the picker, and leaving it there would
    // offer a file the next turn refuses.
    refreshAttachCapabilities();
    if (!answer.success) {
      setEndpointError(answer.error || "The endpoint in force could not be read.");
      return;
    }
    // The answer carries the endpoint under its own key, beside `success`.
    const endpoint = answer.endpoint || {};
    const vendors = catalogue.success ? catalogue.vendors || [] : [];
    if (!catalogue.success) setEndpointError(catalogue.error || "The vendor list could not be read.");
    // The routes carry both the protocol menu and the address that belongs to each choice.
    if (catalogue.success && catalogue.default_protocols) {
      PU.vendorDefaultProtocols = catalogue.default_protocols;
    }
    if (catalogue.success && catalogue.routes) PU.vendorRoutes = catalogue.routes;
    // The settings that belong to the model are kept where its form reads them. They travel with
    // the endpoint because that is what they are properties of, and a `null` here is a setting
    // nobody stated rather than a zero.
    PU.endpointParamsShown = {
      temperature: endpoint.temperature === undefined ? null : endpoint.temperature,
      max_tokens: endpoint.max_tokens === undefined ? null : endpoint.max_tokens,
      top_p: endpoint.top_p === undefined ? null : endpoint.top_p,
      seed: endpoint.seed === undefined ? null : endpoint.seed,
      context_window: endpoint.context_window === undefined ? null : endpoint.context_window,
      // A string rather than a number, but it travels with the endpoint for the same reason: the
      // level is a property of the model, and its form is the only place that writes it.
      thinking: endpoint.thinking === undefined ? "auto" : endpoint.thinking,
    };
    // No catalogue is asked for here: the model in force is drawn as the one option, and the
    // vendor's own list arrives when the menu is opened.
    renderEndpointChoices(endpoint.vendor, vendors, endpoint.model, null, "", endpoint.host,
                         endpoint.protocol || "");
  } catch (e) {
    console.error("loadEndpoints error:", e);
    setEndpointError(String(e && e.message ? e.message : e));
  }
}

// Every vendor this build carries is on offer, not just the one in force: a menu holding the
// current name alone could not be used to leave it. Redrawn only when the list differs, so a
// reader choosing in an open dropdown keeps it.
function renderVendors(vendors, vendor) {
  const { vendorSelect } = PU.composer;
  if (!vendorSelect) return;
  const known = vendors || [];
  // A page whose vendor list could not be read still names the one in force, rather than
  // showing an empty menu that looks like a build with no vendors.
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

// What the vendor serves, kept where the menu in the bar can read it. There is no control in this
// file to fill any more: the model is chosen from the bar, so a catalogue arriving here is a fact
// about the vendor rather than something to write into a form. The one thing that does belong
// here is the refusal -- a vendor that cannot say what it serves is a reason the reader should
// see, and it is reported where the vendor form reports its own.
function renderModels(models, current, error) {
  if (current) PU.endpointModelShown = current;
  if (Array.isArray(models)) PU.modelsShown = models.slice();
  setEndpointError(error || "");
}

// The vendor menu and the model menu are drawn from one answer: what this build carries, and the
// endpoint in force. The model is written here and not again by the label, so the dialog holds one
// story about which model runs.
function renderEndpointChoices(vendor, vendors, model, models, modelError, host, protocol) {
  renderVendors(vendors, vendor);
  PU.protocolShown = protocol || "";
  PU.endpointProtocolShown = protocol || "";
  renderProtocolChoices(vendor, PU.protocolShown);
  if (model) PU.endpointModelShown = model;
  renderModels(models, model, modelError);
  // `host` is forwarded even when the answer carried none: an empty address is the server saying
  // the vendor's default applies, which is a value the field has to show rather than keep.
  setEndpointLabel(vendor, null, host === undefined ? "" : host);
}

// The routes a product answers, drawn beside its name. A product with one route hides the field:
// a menu of one is a question with nothing to answer, and the product's first route is what a
// file naming no protocol already means. The first option is left empty for the same reason -- it is
// the product's default, and the server writes no `protocol` key for it.
function vendorRoutes(vendor) {
  return (PU.vendorRoutes && PU.vendorRoutes[vendor]) || [];
}

function vendorDefaultProtocol(vendor) {
  if (PU.vendorDefaultProtocols && PU.vendorDefaultProtocols[vendor]) {
    return PU.vendorDefaultProtocols[vendor];
  }
  return vendorDefaultProtocol(vendor);
}

function protocolNames(vendor) {
  return vendorRoutes(vendor).map((route) => route.protocol);
}

function routeAddress(vendor, protocol) {
  const routes = vendorRoutes(vendor);
  const route = routes.find((item) => item.protocol === protocol);
  if (route) return route.host || "";
  if (!protocol && routes.length > 0) return routes[0].host || "";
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

// The route a product answers when a file names none.
function vendorDefaultProtocol(vendor) {
  const protocols = protocolNames(vendor);
  return protocols.length > 0 ? protocols[0] : "";
}

function setEndpointError(message) {
  const el = document.getElementById("gw-error");
  if (!el) return;
  el.textContent = message || "";
  el.hidden = !message;
}

// POST to `/api/endpoint` and answer with what went wrong, or `""` if nothing did. A refusal is
// the server's answer, and the message is the whole of what the reader needs: the status and the
// body carry no more than the error string already says. Both forms write this route, so the
// reading of a failed write is written once.
async function postEndpoint(payload, what) {
  try {
    const data = await postJson("/api/endpoint", payload);
    return data.success ? "" : data.error || what;
  } catch (e) {
    return (e && e.body && e.body.error) || `${what}: ${e.message}`;
  }
}

// A chosen endpoint is written back by the server, so the next start uses it too. The reply is
// the same shape the GET answers in, and is drawn the same way rather than assuming the choice
// took: a vendor may refuse a model, and the page should show what is now in force.
//
// The model is settled before the request: what one vendor serves is not what the next one
// serves, so a name carried over from the old vendor is replaced by one the new vendor lists.
// A catalogue that says nothing -- unreadable, or answered empty -- settles nothing, and a switch
// to another vendor with nothing settled is refused rather than written with the name the
// vendor being left owns.
//
// `host` is only sent when the caller names one. An address belongs to the vendor it was typed
// for, so a switch to a different vendor posts none and takes whatever that vendor's table
// says; the address on screen is the old vendor's and means nothing to the new one.
async function chooseEndpoint(vendor, model, host, protocol) {
  if (!vendor) return;
  const sent = vendor;
  const route = protocol || vendorDefaultProtocol(sent);
  const entry = await loadModelsFor(sent, route);
  // A model name is a fact about the vendor it is in force for, and the name this form carries
  // is the one in force: it belongs to the vendor being left. A catalogue with entries is the
  // only thing that may settle the model for a vendor being switched to -- it keeps a name it
  // genuinely lists and otherwise takes its first. A catalogue that says nothing -- unreadable,
  // or answered empty -- settles nothing, so the switch is refused with the reason rather than
  // written with a borrowed name. Re-saving the vendor in force is the one case where the name
  // in force may stand: it is that vendor's own.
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
  const payload = { vendor: sent, protocol: route, model: chosen };
  // Present and empty is the reader asking for the vendor's default back, which is not the same
  // request as not mentioning the address at all.
  if (host !== undefined) payload.host = host;
  let failure = await postEndpoint(payload, "The endpoint could not be changed");
  // Redrawn first and reported second: the redraw is what puts the fields back in agreement with
  // the server, and a message written before it would be a message the redraw then erased. On
  // success the fields are the server's answer, so nothing is left to say. A refusal skips the
  // redraw -- nothing changed -- so its message is written at once rather than after a round trip
  // that has nothing to report.
  if (failure) {
    setEndpointError(failure);
    return false;
  }
  await loadEndpoints();
  setEndpointError("");
  return true;
}

// The sheet's one Save: where the conversation goes, which model answers, and how it answers,
// written as one request. The route is named whenever the sheet shows the choice, the address
// goes as typed including empty -- an emptied field is the reader asking for the vendor's own
// address back -- and a number box that was emptied is a setting the reader cleared, sent as
// null: the file then holds no key for it rather than a number nobody chose. A box that cannot
// be read as a number is a typo and is refused here, before a request that would only carry the
// same problem.
async function saveSettings() {
  const { vendorSelect, addressInput, protocolSelect } = PU.composer;
  const vendor = vendorSelect ? vendorSelect.value : "";
  if (!vendor) {
    setEndpointError("Pick a vendor.");
    return false;
  }
  const protocol = protocolSelect && !document.getElementById("protocol-field").hidden
    ? protocolSelect.value : vendorDefaultProtocol(vendor);
  const host = addressInput ? addressInput.value.trim() : "";
  const menu = document.getElementById("md-name");
  const typed = document.getElementById("md-typed");
  const model = PU.modelTyped ? (typed ? typed.value.trim() : "") : (menu ? menu.value.trim() : "");
  if (!model) {
    modelError(PU.modelTyped
      ? "Name a model: this account's catalogue is empty, so nothing is listed to pick."
      : "Pick a model from the list.");
    return false;
  }
  const payload = { vendor, protocol, model, host };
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
      modelError(`"${key.replace(/_/g, " ")}" must be a number.`);
      return false;
    }
    payload[key] = value;
  }
  payload.thinking = fieldValue("md-thinking") || "auto";
  let failure = await postEndpoint(payload, "The endpoint could not be changed");
  // Three of the settings this sheet writes are also session overrides, and an override outranks
  // the file: writing the file while a stale override stands would leave the reader looking at
  // the number the override still holds, not the one they just saved. Clearing them is what
  // makes the file's value the value in force.
  if (!failure) {
    for (const name of ["temperature", "max_tokens", "thinking"]) {
      try {
        const cleared = await postJson("/api/settings", { name, value: null });
        if (cleared.success) renderSettings(cleared.settings);
      } catch (_) {
        // A setting that could not be cleared leaves its override in force; the file is still
        // written, and the next read of `/api/endpoint` shows which number won.
      }
    }
  }
  if (failure) {
    setEndpointError(failure);
    return false;
  }
  modelError("");
  await loadEndpoints();
  setEndpointError("");
  return true;
}


