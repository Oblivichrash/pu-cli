// SPDX-License-Identifier: GPL-3.0-only

"use strict";

function settingsFill() {
  const { productSelect, addressInput, protocolSelect } = PU.composer;
  if (productSelect) productSelect.value = PU.productShown || "";
  renderProtocolChoices(PU.productShown || "",
                        PU.protocolShown || productDefaultProtocol(PU.productShown || ""));
  if (protocolSelect && PU.protocolShown) protocolSelect.value = PU.protocolShown;
  if (addressInput) addressInput.value = PU.modelBindingAddressShown || "";
  setModelBindingError("");
  const shownProduct = productSelect ? productSelect.value : PU.productShown;
  const shownProtocol = PU.protocolShown || productDefaultProtocol(shownProduct);
  const cached = modelCatalogueFor(shownProduct, shownProtocol);
  PU.reasoningChoiceTouched = false;
  fillModelChoices(cached ? cached.models : [], PU.modelBindingModelShown || "", "", false);
  const numbers = {
    "md-temperature": PU.modelBindingParamsShown.temperature,
    "md-max-tokens": PU.modelBindingParamsShown.max_tokens,
    "md-top-p": PU.modelBindingParamsShown.top_p,
    "md-frequency-penalty": PU.modelBindingParamsShown.frequency_penalty,
    "md-presence-penalty": PU.modelBindingParamsShown.presence_penalty,
    "md-seed": PU.modelBindingParamsShown.seed,
    "md-context-window": PU.modelBindingParamsShown.context_window,
  };
  for (const [id, value] of Object.entries(numbers)) {
    const input = document.getElementById(id);
    if (input) input.value = showNumber(value);
  }
  renderReasoningChoices();
  modelError("");
  loadModelsFor(shownProduct, shownProtocol);
}

function fieldValue(id) {
  const el = document.getElementById(id);
  return el ? el.value : "";
}

function showNumber(value) {
  if (value === null || value === undefined) return "";
  const n = Number(value);
  if (!Number.isFinite(n)) return "";
  return String(Math.round(n * 1e6) / 1e6);
}

function renderReasoningChoices() {
  const select = document.getElementById("md-reasoning-effort");
  const budget = document.getElementById("md-reasoning-budget");
  const product = (PU.composer.productSelect ? PU.composer.productSelect.value : "") || PU.productShown;
  const protocol = PU.protocolShown || productDefaultProtocol(product);
  const route = productRoutes(product).find((item) => item.protocol === protocol);
  const control = route ? route.reasoning_control : "none";
  if (select) select.parentElement.hidden = control !== "effort";
  if (budget) budget.parentElement.hidden = control !== "budget";
  if (!select) return;
  const levels = reasoningLevelsNow();
  const held = select.value;
  const named = String(PU.modelBindingParamsShown.reasoning_effort || "auto");
  const wanted = PU.reasoningChoiceTouched && levels.includes(held) ? held : named;
  const target = levels.includes(wanted) ? wanted : levels[0];
  select.replaceChildren();
  for (const level of levels) select.append(new Option(level, level));
  select.value = target;
  if (budget) budget.value = PU.modelBindingParamsShown.reasoning_budget === null
    || PU.modelBindingParamsShown.reasoning_budget === undefined
    ? "" : String(PU.modelBindingParamsShown.reasoning_budget);
}

function wireReasoningChoices() {
  const menu = document.getElementById("md-name");
  const typed = document.getElementById("md-typed");
  const select = document.getElementById("md-reasoning-effort");
  if (menu) menu.addEventListener("change", () => {
    renderReasoningChoices();
    renderCatalogueNote();
  });
  if (typed) typed.addEventListener("input", () => {
    renderReasoningChoices();
    renderCatalogueNote();
  });
  if (select) {
    select.addEventListener("change", () => { PU.reasoningChoiceTouched = true; });
  }
}

function fillModelChoices(models, current, error, loading) {
  const menu = document.getElementById("md-name");
  const typed = document.getElementById("md-typed");
  const menuField = document.getElementById("md-name-field");
  const typedField = document.getElementById("md-typed-field");
  const loadingEl = document.getElementById("md-loading");
  if (!menu) return;
  const known = (models || []).slice();
  const shown = current === undefined ? PU.modelBindingModelShown || "" : current;
  const empty = known.length === 0;
  if (shown && !known.some((m) => m.id === shown)) known.unshift({id: shown});

  PU.modelTyped = empty;
  if (loadingEl) loadingEl.hidden = !loading;
  menu.textContent = "";
  if (menuField) menuField.hidden = empty;
  if (typedField) typedField.hidden = !empty;
  if (empty) {
    if (typed) typed.value = shown;
    if (error) {
      modelError("The catalogue could not be read (" + error + "). Name a model this product serves.");
    } else if (!loading && shown) {
      modelError("This account's catalogue is empty; the name in force is offered until you name another.");
    } else if (!loading) {
      modelError("");
    }
    if (!loading) renderReasoningChoices();
    return;
  }
  for (const model of known) {
    menu.append(new Option(model.label || model.id, model.id));
    if (model.summary) menu.options[menu.options.length - 1].title = model.summary;
  }
  if (shown) menu.value = shown;
  modelError("");
  renderReasoningChoices();
  renderCatalogueNote();
}

function renderCatalogueNote() {
  const note = document.getElementById("md-catalogue-note");
  if (!note) return;
  const menu = document.getElementById("md-name");
  const typed = document.getElementById("md-typed");
  const selected = PU.modelTyped ? (typed ? typed.value.trim() : "") : (menu ? menu.value : "");
  const model = (PU.modelsShown || []).find((item) => item.id === selected);
  note.replaceChildren();
  if (!model) {
    note.hidden = true;
    return;
  }
  const caps = model.capabilities || {};
  const facts = [];
  if (Number.isFinite(caps.max_input_tokens)) facts.push(`max_input_tokens: ${caps.max_input_tokens.toLocaleString()}`);
  if (Array.isArray(caps.supported_endpoints) && caps.supported_endpoints.length > 0) {
    facts.push(`supported_endpoints: ${caps.supported_endpoints.join(", ")}`);
  }
  if (Array.isArray(caps.efforts) && caps.efforts.length > 0) facts.push(`efforts: ${caps.efforts.join(", ")}`);
  if (caps.default_effort) facts.push(`default_effort: ${caps.default_effort}`);
  for (const key of ["tools", "images", "structured_output", "thinking", "reasoning"]) {
    if (caps[key] === true) facts.push(key);
  }
  if (caps.only_reasoning) facts.push("only_reasoning");
  if (caps.can_disable_reasoning === true) facts.push("can_disable_reasoning");
  if (Array.isArray(caps.modalities && caps.modalities.input) && caps.modalities.input.length > 0) {
    facts.push(`input: ${caps.modalities.input.join(", ")}`);
  }
  if (caps.credits) facts.push(`credits: ${caps.credits}`);
  if (!model.summary && facts.length === 0) {
    note.hidden = true;
    return;
  }
  const name = document.createElement("div");
  name.className = "catalogue-name";
  name.textContent = model.label && model.label !== model.id ? `${model.id} · ${model.label}` : model.id;
  note.appendChild(name);
  if (facts.length > 0) {
    const line = document.createElement("div");
    line.className = "catalogue-facts";
    line.textContent = facts.join("  /  ");
    note.appendChild(line);
  }
  if (model.summary) {
    const summary = document.createElement("p");
    summary.className = "catalogue-summary";
    summary.textContent = model.summary;
    note.appendChild(summary);
  }
  note.hidden = false;
}

function modelError(message) {
  const el = document.getElementById("md-error");
  if (!el) return;
  el.textContent = message || "";
  el.hidden = !message;
}

async function withBusy(button, work) {
  if (!button) return work();
  if (button.getAttribute("aria-busy") === "true") return undefined;
  const label = button.textContent;
  button.setAttribute("aria-busy", "true");
  button.disabled = true;
  button.textContent = "Saving…";
  try {
    return await work();
  } finally {
    button.removeAttribute("aria-busy");
    button.disabled = false;
    button.textContent = label;
  }
}

wireReasoningChoices();
