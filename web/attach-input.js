// SPDX-License-Identifier: GPL-3.0-only
// What the page lets a message carry besides its words.
//
// Three ways in, in the order they are used: paste is what a screenshot produces, a drop is what
// a file manager produces, and the picker is what is left. All three end in `addFile`, so the
// one place that talks to the server is the one place a change to the upload looks at.
//
// The bytes are uploaded as they arrive rather than with the message. A picture is stored under
// an id the server hands back, and the `run` frame carries only those ids: a turn's frame stays
// as small as its words, and a page that uploads and then closes its tab has spent a store the
// server already knows how to evict rather than a connection it now has to finish.

"use strict";

// What is waiting to be sent, in the order it was chosen. Each entry is what `POST
// /api/attachment` answered: `{ id, media_type, name }`. Held here rather than in the DOM so a
// re-render of the strip cannot lose an upload that is still in flight.
PU.attachments = [];

const ATTACH_MAX_BYTES = 8 * 1024 * 1024;

// What the gateway in force takes, as `/api/capabilities` answered it: `{ kinds, accept }`. A
// file type is offered or refused by that answer rather than by a list written here, which
// would be a second copy of the gateway table and would disagree with it the day a product
// changed. Empty until the answer arrives, and an empty list means "nothing is known yet"
// rather than "nothing is allowed" -- a file dropped in that window is let through and refused
// by the turn, which is the same answer arrived at one step later.
PU.attachKinds = [];

function attachableType(type) {
  if (PU.attachKinds.length === 0) return true;
  if (PU.attachKinds.includes("image") && type.startsWith("image/")) return true;
  if (PU.attachKinds.includes("text") && type.startsWith("text/")) return true;
  // `file` is the kinds no picture and no text block carries: a document the gateway reads as
  // an attachment in its own right rather than as words.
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
    // The name of the attachment is the button's accessible label, so a reader hears which
    // one it is removing rather than a row of identical "remove" presses.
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
  if (typeof createSystemMessage === "function") createSystemMessage(message);
}

// One file, one request. `fetch` rather than the JSON helper, because this body is bytes and
// the helper wraps everything as JSON: the media type rides in a header instead of in an
// envelope, which is also what lets the server answer 415 without parsing anything.
async function addFile(file) {
  if (!file) return;
  if (!attachableType(file.type)) {
    // The message names what this gateway does take, because "not an image or a text file" was
    // the old answer and it was the page's own opinion rather than the gateway's.
    const takes = PU.attachKinds.includes("file")
                      ? "images, text files and documents"
                      : "images and text files";
    attachFailed(`'${file.name || "that file"}' cannot be sent to this gateway, which takes ${takes}.`);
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
        // A file the browser cannot name a type for sends `application/octet-stream` rather
        // than an empty header: the header is what the store reads, and an empty one is a
        // request that said nothing rather than a file of unknown kind.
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

// Every file in a list, in order, so a multi-file drop keeps the order it was dropped in
// rather than the order the uploads happen to finish.
function addFiles(files) {
  for (const file of files) addFile(file);
}

function clearAttachments() {
  if (PU.attachments.length === 0) return;
  PU.attachments = [];
  renderAttachStrip();
}

// The ids a `run` frame carries. Empty when nothing is attached, which is most messages.
function attachmentIds() {
  return PU.attachments.map((attachment) => attachment.id);
}

// Asks the gateway what it carries and points the file picker at that answer. Called when the
// backend changes as well as at load, because a switch from Anthropic to Ollama takes `file` off
// the list and leaves the picker offering a document the next turn would refuse.
async function refreshAttachCapabilities() {
  try {
    const response = await fetch("/api/capabilities");
    if (!response.ok) return;
    const body = await response.json();
    PU.attachKinds = Array.isArray(body.kinds) ? body.kinds : [];
    const picker = document.getElementById("attach-file");
    // An empty `accept` is "anything", which is what a gateway that stated no kinds has.
    if (picker) picker.accept = body.accept || "";
  } catch {
    // A server that cannot answer leaves the list empty, and `attachableType` lets everything
    // through: the turn is the place a gateway refuses what it cannot carry, and a page that
    // refused first on a guess would be the second opinion that is wrong.
  }
}

function installAttachInput() {
  const input = PU.composer.inputEl;
  const form = document.getElementById("composer");

  if (input) {
    // Paste is first because a screenshot is the common case, and by the time a reader has
    // saved one to disk they have already lost the habit this is trying to build.
    input.addEventListener("paste", (event) => {
      const files = Array.from(event.clipboardData?.files || []);
      if (files.length === 0) return;
      // Only taken when there is something to take: a paste of words must still paste words.
      event.preventDefault();
      addFiles(files);
    });
  }

  if (form) {
    // `dragover` has to be refused or the browser opens the file instead of the page taking it.
    // The class is what draws the drop target, and it is removed on every exit because a drag
    // that leaves the window never fires `dragleave` on the element it started on.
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
      // Cleared so choosing the same file twice still fires a change.
      picker.value = "";
    });
  }
}
