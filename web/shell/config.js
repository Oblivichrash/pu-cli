// SPDX-License-Identifier: GPL-3.0-only

"use strict";

function settingsPage() {
  return document.getElementById("settings-page");
}

function modelPage() {
  return document.getElementById("model-page");
}

function openPage(page, selector) {
  if (!page) return;
  if (PU.isStreaming) {
    showNotice("A reply is still arriving. Wait for it to finish, or stop it, before changing the configuration.");
    return;
  }
  for (const other of [modelPage(), settingsPage()]) {
    if (other && other !== page) other.hidden = true;
  }
  const main = document.querySelector("main");
  if (main) main.hidden = true;
  page.hidden = false;
  if (selector) {
    requestAnimationFrame(() => {
      const field = page.querySelector(selector);
      if (!field) return;
      field.focus({ preventScroll: false });
      const holder = field.closest(".field") || field;
      for (const lit of page.querySelectorAll(".field-flash")) {
        if (lit !== holder) lit.classList.remove("field-flash");
      }
      holder.classList.add("field-flash");
      clearTimeout(holder.flashTimer);
      holder.flashTimer = setTimeout(() => holder.classList.remove("field-flash"), 1200);
    });
  }
}

function closePages() {
  for (const page of [modelPage(), settingsPage()]) {
    if (page) page.hidden = true;
  }
  const main = document.querySelector("main");
  if (main) main.hidden = false;
}

function configPageEvents() {
  const opener = document.getElementById("config-open");
  if (opener) opener.addEventListener("click", () => openPage(settingsPage(), "#panel-tools"));
  const agentOpener = document.getElementById("agent-open");
  if (agentOpener) agentOpener.addEventListener("click", () => openPage(modelPage(), "#product-select"));
  const save = document.getElementById("model-save");
  if (save) {
    save.addEventListener("click", async () => {
      const ok = await withBusy(save, saveSettings);
      if (ok) closePages();
    });
  }
  const voiceSave = document.getElementById("voice-save");
  if (voiceSave) {
    voiceSave.addEventListener("click", async () => {
      const ok = await withBusy(voiceSave, saveTranscription);
      if (!ok) return;
      await loadTranscription();
    });
  }
  const webSearchSave = document.getElementById("web-search-save");
  if (webSearchSave) {
    webSearchSave.addEventListener("click", async () => {
      const ok = await withBusy(webSearchSave, saveWebSearch);
      if (!ok) return;
      await loadWebSearch();
    });
  }
  const voiceAddress = document.getElementById("voice-address");
  if (voiceAddress) {
    voiceAddress.addEventListener("input", () => {
      if (!voiceAddress.value.trim()) {
        const path = document.getElementById("voice-path");
        if (path) path.value = "";
      }
    });
  }
  for (const page of [modelPage(), settingsPage()]) {
    if (!page) continue;
    const close = page.querySelector(".page-back");
    if (close) close.addEventListener("click", closePages);
  }
  document.addEventListener("keydown", (e) => {
    if (e.key !== "Escape") return;
    if (modelPage() && !modelPage().hidden) {
      e.preventDefault();
      closePages();
    } else if (settingsPage() && !settingsPage().hidden) {
      e.preventDefault();
      closePages();
    }
  });
}

configPageEvents();
