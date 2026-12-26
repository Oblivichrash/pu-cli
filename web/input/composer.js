// SPDX-License-Identifier: GPL-3.0-only

"use strict";

function renderSendButton() {
  const { sendBtn } = PU.composer;
  const sendPaths = sendBtn.querySelectorAll(".icon-send");
  const stopPath = sendBtn.querySelector(".icon-stop");
  const stopping = PU.stopRequested;
  const streaming = PU.isStreaming;
  for (const path of sendPaths) path.toggleAttribute("hidden", streaming);
  stopPath.toggleAttribute("hidden", !streaming);
  sendBtn.classList.toggle("stop", streaming);
  sendBtn.disabled = stopping;
  sendBtn.setAttribute("aria-label", streaming ? (stopping ? "Stopping" : "Stop") : "Send");
  sendBtn.title = streaming ? (stopping ? "Stopping…" : "Stop the reply") : "Send (Enter)";
}

const COMPOSER_INPUT_LINE_HEIGHT = 24;
const COMPOSER_INPUT_MAX_HEIGHT = COMPOSER_INPUT_LINE_HEIGHT * 5;

function resizeComposerInput() {
  const input = PU.composer.inputEl;
  if (!input) return;
  input.style.height = "auto";
  input.style.height = Math.min(input.scrollHeight, COMPOSER_INPUT_MAX_HEIGHT) + "px";
}

function setSendButtonState(streaming) {
  PU.isStreaming = streaming;
  for (const control of document.querySelectorAll("[data-setting]")) {
    control.disabled = streaming;
  }
  if (PU.composer.settingsReset) PU.composer.settingsReset.disabled = streaming;
  renderSendButton();
}

function stopReply() {
  if (!sendFrame("cancel")) {
    setSendButtonState(false);
    return;
  }
  PU.stopRequested = true;
  removeCurrentAssistantMessage();
  renderSendButton();
}

// Voice input: record through the browser, transcribe through /api/transcribe,
// then place the words in the composer so the reader can edit before sending.
async function startRecording() {
  if (!navigator.mediaDevices || !navigator.mediaDevices.getUserMedia) {
    showNotice("This browser cannot record audio.");
    return;
  }
  if (PU.recording) return;
  try {
    const stream = await navigator.mediaDevices.getUserMedia({ audio: true });
    const recorder = new MediaRecorder(stream);
    PU.mediaRecorder = recorder;
    PU.audioChunks = [];
    recorder.ondataavailable = (event) => {
      if (event.data && event.data.size > 0) PU.audioChunks.push(event.data);
    };
    recorder.onstop = () => {
      stream.getTracks().forEach((track) => track.stop());
    };
    recorder.start(200);
    PU.recording = true;
    renderMicButton();
  } catch (error) {
    showNotice("Could not start recording: " + (error && error.message ? error.message : String(error)));
  }
}

async function stopRecording() {
  const recorder = PU.mediaRecorder;
  if (!recorder || !PU.recording) return;
  PU.recording = false;
  renderMicButton();
  return new Promise((resolve) => {
    recorder.onstop = async () => {
      try {
        const blob = new Blob(PU.audioChunks, { type: "audio/webm" });
        const body = await postAudio("/api/transcribe", blob);
        const text = body && body.text ? String(body.text) : "";
        if (text) {
          const input = PU.composer.inputEl;
          input.value = text;
          resizeComposerInput();
          input.focus();
        }
      } catch (error) {
        showNotice("Transcription failed: " + (error && error.body && error.body.error
          ? error.body.error
          : error && error.message ? error.message : String(error)));
      } finally {
        PU.mediaRecorder = null;
        PU.audioChunks = [];
        resolve();
      }
    };
    recorder.stop();
  });
}

function renderMicButton() {
  const btn = document.getElementById("mic");
  if (!btn) return;
  const available = PU.transcriptionAvailable === true;
  btn.hidden = !available;
  if (!available) return;
  btn.classList.toggle("recording", PU.recording === true);
  btn.setAttribute("aria-label", PU.recording ? "Stop recording" : "Record voice");
  btn.title = PU.recording ? "Stop recording" : "Record voice";
}

function sendText(text, existing, forcedTurn, attachments) {
  if (!text && (!attachments || attachments.length === 0)) return false;
  if (!PU.ws || PU.ws.readyState !== WebSocket.OPEN) {
    showNotice("Not connected to the server.");
    return false;
  }
  PU.stopRequested = false;
  const turn = forcedTurn || (existing ? Number(existing.dataset.turn) || PU.chainLength + 1
                                        : PU.chainLength + 1);
  const el = existing ||
      createMessage("user", [{ id: newBlockId(BLOCK_TYPES.TEXT), kind: BLOCK_TYPES.TEXT, text, children: [] }], turn, text);
  el.dataset.turn = String(turn);
  el.dataset.text = text;
  startAssistantMessage();
  setSendButtonState(true);
  const frame = { text };
  if (attachments && attachments.length > 0) frame.attachments = attachments;
  sendFrame("run", frame);
  if (typeof clearAttachments === "function") clearAttachments();
  return true;
}

function sendMessage() {
  if (PU.isStreaming) {
    stopReply();
    return;
  }
  if (PU.editing) {
    sendEdit();
    return;
  }

  const input = PU.composer.inputEl;
  const text = input.value.trim();
  const pending = typeof attachmentIds === "function" ? attachmentIds() : [];
  if (!text && pending.length === 0) return;
  if (PU.ws && PU.ws.readyState === WebSocket.OPEN) {
    input.value = "";
    input.style.height = "auto";
  }
  sendText(text, undefined, undefined, pending);
}


function beginEdit(el, event, fromButton) {
  if (!fromButton && event &&
      event.target.closest("a, button, .block-tool, .block-thinking")) {
    return;
  }
  const selection = window.getSelection();
  if (selection && selection.toString().trim()) return;
  if (PU.isStreaming) {
    showNotice("Cannot edit while a reply is streaming.");
    return;
  }
  const turn = turnOf(el);
  if (!turn) {
    showNotice("This message has no turn to edit.");
    return;
  }
  if (PU.editing && PU.editing.el === el) {
    PU.composer.inputEl.focus();
    return;
  }
  if (PU.editing) cancelEdit(false);
  PU.editing = { el, turn, original: el.dataset.text || "" };
  el.classList.add("editing");
  PU.composer.inputEl.value = PU.editing.original;
  resizeComposerInput();
  setComposerMode("edit");
  PU.composer.inputEl.focus();
  const end = PU.composer.inputEl.value.length;
  PU.composer.inputEl.setSelectionRange(end, end);
}

function cancelEdit(restore) {
  const editing = PU.editing;
  PU.editing = null;
  if (editing) editing.el.classList.remove("editing");
  setComposerMode("new");
  if (restore && !PU.isStreaming) {
    PU.composer.inputEl.value = "";
    resizeComposerInput();
  }
}

function setComposerMode(mode) {
  const input = PU.composer.inputEl;
  if (mode === "edit") {
    input.placeholder =
        "Editing this message… (Enter to replace it, Shift+Enter for a newline, Escape to cancel)";
    input.dataset.editing = "1";
  } else {
    delete input.dataset.editing;
    input.placeholder = "Type a message… (Enter to send, Shift+Enter for a newline)";
  }
  renderSendButton();
}

async function sendEdit() {
  const editing = PU.editing;
  if (!editing) return false;
  const text = PU.composer.inputEl.value.trim();
  if (!text) return false;
  if (text === editing.original) {
    cancelEdit(true);
    return false;
  }
  const dropped = [];
  for (let node = editing.el; node; node = node.nextElementSibling) {
    dropped.push(node);
  }
  try {
    await postJson("/api/rewind", { turn: editing.turn });
  } catch (e) {
    showNotice("Could not step back: " + e.message);
    return false;
  }
  for (const node of dropped) node.remove();
  if (PU.currentAssistantEl && !PU.composer.messagesEl.contains(PU.currentAssistantEl)) {
    PU.currentAssistantEl = null;
    PU.currentAssistantBlocks = [];
  }
  PU.editing = null;
  editing.el.classList.remove("editing");
  setComposerMode("new");
  PU.composer.inputEl.value = "";
  resizeComposerInput();
  await refreshChainLength();
  return sendText(text, null, editing.turn);
}
