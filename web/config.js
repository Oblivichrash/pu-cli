// SPDX-License-Identifier: GPL-3.0-only

"use strict";

function configDialog() {
  return document.getElementById("config-dialog");
}

function configOpen(selector) {
  const dialog = configDialog();
  if (!dialog || dialog.open) return;
  if (PU.isStreaming) {
    showNotice("A reply is still arriving. Wait for it to finish, or stop it, before changing the configuration.");
    return;
  }
  settingsFill();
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

function configDialogEvents() {
  const dialog = configDialog();
  const opener = document.getElementById("config-open");
  if (opener) opener.addEventListener("click", () => configOpen());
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
