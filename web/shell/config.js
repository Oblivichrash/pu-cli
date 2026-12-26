// SPDX-License-Identifier: GPL-3.0-only

"use strict";

function configDialog() {
  return document.getElementById("config-dialog");
}

function configOpen(selector, sessionOnly) {
  const dialog = configDialog();
  if (!dialog || dialog.open) return;
  if (PU.isStreaming) {
    showNotice("A reply is still arriving. Wait for it to finish, or stop it, before changing the configuration.");
    return;
  }
  const save = document.getElementById("config-save");
  if (save) save.hidden = Boolean(sessionOnly);
  settingsFill();
  const sections = dialog.querySelectorAll(".config-section");
  for (const section of sections) {
    const modelSection = section.querySelector("#product-select, #md-name, #md-typed");
    section.hidden = Boolean(sessionOnly && modelSection);
  }
  dialog.showModal();
  if (selector) {
    requestAnimationFrame(() => {
      const field = dialog.querySelector(selector);
      if (!field) return;
      field.focus({ preventScroll: false });
      const holder = field.closest(".field") || field;
      for (const lit of dialog.querySelectorAll(".field-flash")) {
        if (lit !== holder) lit.classList.remove("field-flash");
      }
      holder.classList.add("field-flash");
      clearTimeout(holder.flashTimer);
      holder.flashTimer = setTimeout(() => holder.classList.remove("field-flash"), 1200);
    });
  }
}

function agentStatusPopover() {
  return document.getElementById("agent-status");
}

function toggleAgentStatus(open) {
  const panel = agentStatusPopover();
  const btn = document.getElementById("agent-open");
  const identity = document.getElementById("composer-identity");
  if (!panel || !btn) return;
  const next = open === undefined ? panel.hidden : open;
  panel.hidden = !next;
  btn.setAttribute("aria-expanded", String(next));
  if (identity) identity.classList.toggle("status-open", next);
}

function configDialogEvents() {
  const dialog = configDialog();
  const opener = document.getElementById("config-open");
  if (opener) opener.addEventListener("click", () => configOpen(null, true));
  const agentOpener = document.getElementById("agent-open");
  if (agentOpener) {
    agentOpener.addEventListener("click", (e) => {
      e.stopPropagation();
      toggleAgentStatus();
    });
  }
  const statusConfigure = document.getElementById("agent-status-configure");
  if (statusConfigure) statusConfigure.addEventListener("click", () => {
    toggleAgentStatus(false);
    configOpen("#product-select");
  });
  const panel = agentStatusPopover();
  if (panel) {
    panel.addEventListener("click", (e) => e.stopPropagation());
    document.addEventListener("click", (e) => {
      if (!panel.hidden && !panel.contains(e.target) && e.target !== agentOpener) {
        toggleAgentStatus(false);
      }
    });
    document.addEventListener("keydown", (e) => {
      if (e.key === "Escape" && !panel.hidden) {
        e.preventDefault();
        toggleAgentStatus(false);
        agentOpener.focus();
      }
    });
  }
  const save = document.getElementById("config-save");
  if (save) {
    save.addEventListener("click", async () => {
      const ok = await withBusy(save, saveSettings);
      if (ok) dialog.close();
    });
  }
  if (!dialog) return;
  dialog.addEventListener("keydown", (e) => {
    if (e.key !== "Escape" || e.target.tagName === "SELECT") return;
  e.preventDefault();
    e.stopPropagation();
    dialog.close();
  });
  dialog.addEventListener("click", (e) => {
    if (e.target === dialog) dialog.close();
  });
}

configDialogEvents();
