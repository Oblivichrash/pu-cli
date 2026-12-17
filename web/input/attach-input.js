// SPDX-License-Identifier: GPL-3.0-only

"use strict";

PU.attachments = [];

const ATTACH_MAX_BYTES = 8 * 1024 * 1024;

PU.attachKinds = [];

function attachableType(type) {
  if (PU.attachKinds.length === 0) return true;
  if (PU.attachKinds.includes("image") && type.startsWith("image/")) return true;
  if (PU.attachKinds.includes("text") && type.startsWith("text/")) return true;
  if (PU.attachKinds.includes("file")) {
    return !type.startsWith("image/") && !type.startsWith("text/");
  }
  return false;
}

function renderAttachStrip() {
  const strip = document.getElementById("attach-strip");
  if (!strip) return;
  strip.replaceChildren();
  strip.hidden = PU.attachments.length === 0;
  for (const attachment of PU.attachments) {
    const chip = document.createElement("div");
    chip.className = "attach-chip";
    if (attachment.media_type.startsWith("image/")) {
      const img = document.createElement("img");
      img.src = `/api/attachment?id=${encodeURIComponent(attachment.id)}`;
      img.alt = "";
      chip.appendChild(img);
    }
    const label = document.createElement("span");
    label.className = "attach-name";
    label.textContent = attachment.name || attachment.media_type;
    chip.appendChild(label);
    const remove = document.createElement("button");
    remove.className = "attach-remove";
    remove.type = "button";
    remove.title = `Remove ${label.textContent}`;
    remove.setAttribute("aria-label", `Remove ${label.textContent}`);
    remove.textContent = "×";
    remove.addEventListener("click", () => {
      PU.attachments = PU.attachments.filter((entry) => entry !== attachment);
      renderAttachStrip();
    });
    chip.appendChild(remove);
    strip.appendChild(chip);
  }
}

function addAttachment(attachment) {
  PU.attachments.push(attachment);
  renderAttachStrip();
}

function attachFailed(message) {
  if (typeof showNotice === "function") showNotice(message);
}

async function addFile(file) {
  if (!file) return;
  if (!attachableType(file.type)) {
    const takes = PU.attachKinds.includes("file")
                      ? "images, text files and documents"
                      : "images and text files";
    attachFailed(`'${file.name || "that file"}' cannot be sent to this product, which takes ${takes}.`);
    return;
  }
  if (file.size > ATTACH_MAX_BYTES) {
    attachFailed(`'${file.name || "that file"}' is larger than ${ATTACH_MAX_BYTES / (1024 * 1024)} MB.`);
    return;
  }
  try {
    const response = await fetch("/api/attachment", {
      method: "POST",
      headers: {
        "Content-Type": file.type || "application/octet-stream",
        "Content-Disposition": `filename="${encodeURIComponent(file.name || "")}"`,
      },
      body: file,
    });
    const body = await response.json().catch(() => ({}));
    if (!response.ok) {
      attachFailed(body.error || `Could not attach '${file.name || "that file"}'.`);
      return;
    }
    addAttachment(body);
  } catch (error) {
    attachFailed(`Could not attach '${file.name || "that file"}': ${error.message}`);
  }
}

function addFiles(files) {
  for (const file of files) addFile(file);
}

function clearAttachments() {
  if (PU.attachments.length === 0) return;
  PU.attachments = [];
  renderAttachStrip();
}

function attachmentIds() {
  return PU.attachments.map((attachment) => attachment.id);
}

async function refreshAttachCapabilities() {
  try {
    const response = await fetch("/api/capabilities");
    if (!response.ok) return;
    const body = await response.json();
    PU.attachKinds = Array.isArray(body.kinds) ? body.kinds : [];
    const picker = document.getElementById("attach-file");
    if (picker) picker.accept = body.accept || "";
  } catch {
  }
}

function installAttachInput() {
  const input = PU.composer.inputEl;
  const form = document.getElementById("composer");

  if (input) {
    input.addEventListener("paste", (event) => {
      const files = Array.from(event.clipboardData?.files || []);
      if (files.length === 0) return;
      event.preventDefault();
      addFiles(files);
    });
  }

  if (form) {
    form.addEventListener("dragover", (event) => {
      if (!event.dataTransfer?.types?.includes("Files")) return;
      event.preventDefault();
      form.classList.add("dropping");
    });
    form.addEventListener("dragleave", () => form.classList.remove("dropping"));
    form.addEventListener("drop", (event) => {
      if (!event.dataTransfer?.files?.length) return;
      event.preventDefault();
      form.classList.remove("dropping");
      addFiles(event.dataTransfer.files);
    });
  }

  const picker = document.getElementById("attach-file");
  const trigger = document.getElementById("attach");
  if (trigger && picker) {
    trigger.addEventListener("click", () => picker.click());
    picker.addEventListener("change", () => {
      addFiles(picker.files);
      picker.value = "";
    });
  }
}
