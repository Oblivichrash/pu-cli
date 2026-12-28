// SPDX-License-Identifier: GPL-3.0-only

"use strict";

function settingsPage() {
  return document.getElementById("settings-page");
}

function modelPage() {
  return document.getElementById("model-page");
}

function pages() {
  return [modelPage(), settingsPage()].filter(Boolean);
}

function openPage(page, selector) {
  if (!page) return;
  if (PU.isStreaming) {
    showNotice("A reply is still arriving. Wait for it to finish, or stop it, before changing the configuration.");
    return;
  }
  for (const other of pages()) {
    if (other !== page) other.hidden = true;
  }
  const main = document.querySelector("main");
  if (main) main.hidden = true;
  page.hidden = false;
  page.scrollTop = 0;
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
  for (const page of pages()) page.hidden = true;
  const main = document.querySelector("main");
  if (main) main.hidden = false;
}

// The settings sidebar is a list of in-page anchors: a link only scrolls its
// section into view and lights itself, and the scroll position — not a stored
// flag — decides which link is active.
function wireSettingsNav() {
  const page = settingsPage();
  if (!page) return;
  const links = Array.from(page.querySelectorAll(".nav-link[data-section]"));
  if (links.length === 0) return;

  const sectionOf = (link) => document.getElementById(link.dataset.section);
  const markActive = (link) => {
    for (const other of links) other.classList.toggle("active", other === link);
  };

  for (const link of links) {
    link.addEventListener("click", () => {
      const section = sectionOf(link);
      if (!section) return;
      markActive(link);
      section.scrollIntoView({ behavior: "smooth", block: "start" });
    });
  }

  markActive(links[0]);

  page.addEventListener("scroll", () => {
    const top = page.scrollTop + 80;
    let active = links[0];
    for (const link of links) {
      const section = sectionOf(link);
      if (section && section.offsetTop <= top) active = link;
    }
    markActive(active);
  }, { passive: true });
}

function configPageEvents() {
  const opener = document.getElementById("config-open");
  if (opener) opener.addEventListener("click", () => openPage(settingsPage(), "#panel-tools"));
  // Every identity entry opens the same model page today: the page edits the
  // binding in force. A further entry is wired the same way so it is never a
  // dead button.
  for (const btn of document.querySelectorAll("#composer-identity .agent-open")) {
    btn.addEventListener("click", () => openPage(modelPage(), "#product-select"));
  }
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
  for (const page of pages()) {
    const close = page.querySelector(".page-back");
    if (close) close.addEventListener("click", closePages);
  }
  wireSettingsNav();
  document.addEventListener("keydown", (e) => {
    if (e.key !== "Escape") return;
    if (pages().some((page) => !page.hidden)) {
      e.preventDefault();
      closePages();
    }
  });
}

configPageEvents();
