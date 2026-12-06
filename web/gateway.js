// SPDX-License-Identifier: GPL-3.0-only
// Where the conversation goes, and how it answers: the two halves of the configuration sheet,
// filled from what is in force and written by one Save.

"use strict";

// The sheet opens on what is in force rather than on what was last typed: every open starts
// from the server's answer, so a draft abandoned last time cannot return as if it had been
// saved. The route is drawn before the address, because the address is the route's default and
// drawing them the other way round would leave the box holding the route about to be left.
function settingsFill() {
  const { gatewaySelect, hostInput, protocolSelect } = PU.composer;
  if (gatewaySelect) gatewaySelect.value = PU.gatewayShown || "";
  renderProtocolChoices(PU.gatewayShown || "", PU.protocolShown || "");
  if (protocolSelect && PU.protocolShown) protocolSelect.value = PU.protocolShown;
  if (hostInput) hostInput.value = PU.backendHostShown || "";
  setBackendError("");
  fillModelChoices(PU.modelsShown || [], PU.backendModelShown || "");
  const numbers = {
    "md-temperature": PU.backendParamsShown.temperature,
    "md-max-tokens": PU.backendParamsShown.max_tokens,
    "md-top-p": PU.backendParamsShown.top_p,
    "md-seed": PU.backendParamsShown.seed,
    "md-context-window": PU.backendParamsShown.context_window,
  };
  for (const [id, value] of Object.entries(numbers)) {
    const input = document.getElementById(id);
    if (input) input.value = showNumber(value);
  }
  // The level is a menu rather than a box, so it is filled from the value in force and falls back
  // to `auto` when nothing is stated: a level the menu does not offer would leave it silently on
  // its first option, and falling back on purpose is not the same thing.
  const thinking = document.getElementById("md-thinking");
  if (thinking) {
    const level = PU.backendParamsShown.thinking;
    const named = level === undefined || level === null || level === "" ? "auto" : String(level);
    const known = Array.from(thinking.options, (option) => option.value);
    thinking.value = known.includes(named) ? named : "auto";
  }
  modelError("");
  // The catalogue for the gateway on show, asked once more so the menu is ready without
  // waiting: the answer is cached, so an open within the minute costs nothing.
  loadModelsFor(PU.gatewayShown || (gatewaySelect ? gatewaySelect.value : ""),
                PU.protocolShown || "");
}

// A field a form may or may not be drawing: empty rather than a missing element, so a reader
// writes one call where they would otherwise look the same id up twice to ask whether it is
// there.
function fieldValue(id) {
  const el = document.getElementById(id);
  return el ? el.value : "";
}

// A float arriving over the protocol is the nearest double to a float32, so 0.7 comes back as
// 0.699999988079071: the server's number is right and its decimal is an artefact of the
// conversion, and printing it would show the reader a precision nobody chose. Six places is
// more than any sampling setting needs and short enough that the artefact is gone; the number
// itself is not changed, only how it is written in a box the reader may never touch.
function showNumber(value) {
  if (value === null || value === undefined) return "";
  const n = Number(value);
  if (!Number.isFinite(n)) return "";
  return String(Math.round(n * 1e6) / 1e6);
}

// The catalogue is the menu's option list, rebuilt in place. The name in force is always one of
// the entries: a catalogue is what a gateway says it serves, which is not always everything it
// answers, and a name that is running must be selectable back out of the menu it sits in. It
// goes first when the catalogue does not list it, so the menu opens on the name in force either
// way -- and a catalogue that could not be read leaves a menu of one, which is the honest
// drawing of a gateway that could not be asked rather than an empty field the reader has to
// guess into.
//
// The one case a menu cannot answer is no entries at all, and that is a state a gateway really
// states: tencent answers `"agents":null,"models":null` for an account with no models
// configured. A menu of nothing is a dead end -- there is nothing to pick and no way to type
// out of it -- so the box takes over in that case and the menu hides. They are never both
// shown, so the form still holds one answer in one place.
function fillModelChoices(models, current, error) {
  const menu = document.getElementById("md-name");
  const typed = document.getElementById("md-typed");
  const menuField = document.getElementById("md-name-field");
  const typedField = document.getElementById("md-typed-field");
  if (!menu) return;
  const known = (models || []).slice();
  const shown = current === undefined ? PU.backendModelShown || "" : current;
  const empty = known.length === 0;
  if (shown && !known.some((m) => m.id === shown)) known.unshift({id: shown});

  // Which control holds the answer, set here rather than re-derived at Save from what looks
  // hidden: one place decides, so the two cannot disagree.
  PU.modelTyped = empty;
  menu.textContent = "";
  if (menuField) menuField.hidden = empty;
  if (typedField) typedField.hidden = !empty;
  // The name is not lost by switching control: whatever was the answer moves across, with the
  // name in force as the fallback, so an empty catalogue does not also mean an empty box.
  if (empty) {
    if (typed) typed.value = shown;
    // Two ways to arrive at an empty list, and they are not the same fact. A catalogue that
    // could not be read says nothing about what the gateway serves, so the reader is told why
    // and left to name what they know works. A catalogue that answered and listed nothing is
    // the gateway saying its account has no models, which is worth saying in its own words
    // rather than inviting a name that will be refused.
    if (error) {
      modelError("The catalogue could not be read (" + error + "). Name a model this gateway serves.");
    } else if (shown) {
      modelError("This account's catalogue is empty; the name in force is offered until you name another.");
    }
    return;
  }
  for (const model of known) {
    menu.append(new Option(model.label || model.id, model.id));
    if (model.summary) menu.options[menu.options.length - 1].title = model.summary;
  }
  // Assigned after the options exist: a value set before its option was drawn is dropped by the
  // browser, and the menu would open on its first entry instead of on the name in force.
  if (shown) menu.value = shown;
  // A menu with entries has nothing to explain, and whatever the last fill said was about a
  // catalogue that is no longer the one on screen.
  modelError("");
}

function modelError(message) {
  const el = document.getElementById("md-error");
  if (!el) return;
  el.textContent = message || "";
  el.hidden = !message;
}

// The button is held while the request runs, because the request can take as long as a connect
// timeout -- a gateway whose host does not answer is asked what it serves before the backend is
// written -- and a button that looked untouched through those seconds reads as one that did not
// take the press. `aria-busy` says the same thing to a reader who is not watching the label.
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

// The bar names the two halves of the sheet; pressing either opens the sheet on that half. The
// gear opens it whole.
function wireSettingsSheet() {
  const save = document.getElementById("config-save");
  if (save) {
    save.addEventListener("click", async () => {
      const ok = await withBusy(save, saveSettings);
      if (ok) configDialog().close();
    });
  }
  const gatewayOpener = document.getElementById("status-gateway");
  if (gatewayOpener) gatewayOpener.addEventListener("click", () => configOpen("#gw-type"));
  const modelOpener = document.getElementById("status-model");
  if (modelOpener) modelOpener.addEventListener("click", () => configOpen("#md-name"));
}

wireSettingsSheet();
