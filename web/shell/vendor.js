// SPDX-License-Identifier: GPL-3.0-only

"use strict";

function settingsFill() {
  const { vendorSelect, addressInput, protocolSelect } = PU.composer;
  if (vendorSelect) vendorSelect.value = PU.vendorShown || "";
  renderProtocolChoices(PU.vendorShown || "",
                        PU.protocolShown || vendorDefaultProtocol(PU.vendorShown || ""));
  if (protocolSelect && PU.protocolShown) protocolSelect.value = PU.protocolShown;
  if (addressInput) addressInput.value = PU.modelBindingAddressShown || "";
  setModelBindingError("");
  const shownVendor = vendorSelect ? vendorSelect.value : PU.vendorShown;
  const shownProtocol = PU.protocolShown || vendorDefaultProtocol(shownVendor);
  const cached = modelCatalogueFor(shownVendor, shownProtocol);
  fillModelChoices(cached ? cached.models : [], PU.modelBindingModelShown || "", "", false);
  const numbers = {
    "md-temperature": PU.modelBindingParamsShown.temperature,
    "md-max-tokens": PU.modelBindingParamsShown.max_tokens,
    "md-top-p": PU.modelBindingParamsShown.top_p,
    "md-seed": PU.modelBindingParamsShown.seed,
    "md-context-window": PU.modelBindingParamsShown.context_window,
  };
  for (const [id, value] of Object.entries(numbers)) {
    const input = document.getElementById(id);
    if (input) input.value = showNumber(value);
  }
  const thinking = document.getElementById("md-thinking");
  if (thinking) {
    thinking.replaceChildren();
    for (const level of thinkingLevelsNow()) thinking.append(new Option(level, level));
    const level = PU.modelBindingParamsShown.thinking;
    const named = level === undefined || level === null || level === "" ? "auto" : String(level);
    const known = Array.from(thinking.options, (option) => option.value);
    thinking.value = known.includes(named) ? named : "auto";
  }
  modelError("");
  loadModelsFor(shownVendor, shownProtocol);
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
      modelError("The catalogue could not be read (" + error + "). Name a model this vendor serves.");
    } else if (!loading && shown) {
      modelError("This account's catalogue is empty; the name in force is offered until you name another.");
    } else if (!loading) {
      modelError("");
    }
    return;
  }
  for (const model of known) {
    menu.append(new Option(model.label || model.id, model.id));
    if (model.summary) menu.options[menu.options.length - 1].title = model.summary;
  }
  if (shown) menu.value = shown;
  modelError("");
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

function wireSettingsSheet() {
  const save = document.getElementById("config-save");
  if (save) {
    save.addEventListener("click", async () => {
      const ok = await withBusy(save, saveSettings);
      if (ok) configDialog().close();
    });
  }
}

wireSettingsSheet();
