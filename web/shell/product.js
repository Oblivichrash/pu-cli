// SPDX-License-Identifier: GPL-3.0-only

"use strict";

function fieldValue(id) {
  const el = document.getElementById(id);
  return el ? el.value : "";
}

function renderReasoningChoices() {
  const select = document.getElementById("md-reasoning-effort");
  const budget = document.getElementById("md-reasoning-budget");
  const product = (PU.composer.productSelect ? PU.composer.productSelect.value : "") || PU.productShown;
  const protocol = PU.protocolShown || productDefaultProtocol(product);
  const route = productRoutes(product).find((item) => item.protocol === protocol);
  const control = route ? route.reasoning_control : "none";
  // Hide the whole row, not just the control: an empty row with a border and a
  // gloss reads as a setting that failed to load.
  const selectField = document.getElementById("md-reasoning-effort-field");
  const budgetField = document.getElementById("md-reasoning-budget-field");
  if (selectField) selectField.hidden = control !== "effort";
  else if (select) select.parentElement.hidden = control !== "effort";
  if (budgetField) budgetField.hidden = control !== "budget";
  else if (budget) budget.parentElement.hidden = control !== "budget";
  if (!select) return;
  const levels = reasoningLevelsNow();
  const held = select.value;
  const named = String(PU.modelBindingParamsShown.reasoning_effort || "auto");
  const wanted = PU.reasoningChoiceTouched && levels.includes(held) ? held : named;
  const target = levels.includes(wanted) ? wanted : levels[0];
  select.replaceChildren();
  for (const level of levels) {
    select.append(new Option(level === "auto" ? "Auto — let the product decide" : level, level));
  }
  select.value = target;
  if (budget) budget.value = PU.modelBindingParamsShown.reasoning_budget === null
    || PU.modelBindingParamsShown.reasoning_budget === undefined
    ? "" : String(PU.modelBindingParamsShown.reasoning_budget);
}

function wireReasoningChoices() {
  const menu = document.getElementById("md-name");
  const typed = document.getElementById("md-typed");
  const select = document.getElementById("md-reasoning-effort");
  const refresh = () => { renderReasoningChoices(); renderModelFacts(); };
  if (menu) menu.addEventListener("change", refresh);
  if (typed) typed.addEventListener("input", refresh);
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
      modelError("Could not load models (" + error + "). Type a model ID this product serves.");
    } else if (!loading && shown) {
      modelError("This account returned no model list. The model in force is kept until you type another.");
    } else if (!loading) {
      modelError("");
    }
    if (!loading) renderReasoningChoices();
    renderModelFacts();
    return;
  }
  for (const model of known) {
    menu.append(new Option(model.label || model.id, model.id));
    if (model.summary) menu.options[menu.options.length - 1].title = model.summary;
  }
  if (shown) menu.value = shown;
  modelError("");
  renderReasoningChoices();
  renderModelFacts();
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
