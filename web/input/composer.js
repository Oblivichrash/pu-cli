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

// Voice input: capture mono PCM through Web Audio, wrap it in WAV on the page,
// and transcribe through /api/transcribe so the server receives a format its
// dictation endpoint can decode. The words land in the composer for editing.
const VOICE_SAMPLE_RATE = 16000;

function wrapPcmAsWav(pcm, sampleRate) {
  const buffer = new ArrayBuffer(44 + pcm.length);
  const view = new DataView(buffer);
  const writeText = (offset, text) => {
    for (let i = 0; i < text.length; i++) view.setUint8(offset + i, text.charCodeAt(i));
  };
  writeText(0, "RIFF");
  view.setUint32(4, 36 + pcm.length, true);
  writeText(8, "WAVE");
  writeText(12, "fmt ");
  view.setUint32(16, 16, true);
  view.setUint16(20, 1, true);
  view.setUint16(22, 1, true);
  view.setUint32(24, sampleRate, true);
  view.setUint32(28, sampleRate * 2, true);
  view.setUint16(32, 2, true);
  view.setUint16(34, 16, true);
  writeText(36, "data");
  view.setUint32(40, pcm.length, true);
  new Uint8Array(buffer, 44).set(pcm);
  return new Blob([buffer], { type: "audio/wav" });
}

function downmixToMono(input, targetRate, sourceRate, carryFraction) {
  const channels = input.numberOfChannels;
  const samples = new Int16Array(Math.ceil((input.length + 1) * targetRate / sourceRate) + 1);
  let written = 0;
  let fraction = carryFraction;
  for (let i = 0; i < input.length; i++) {
    let sample = 0;
    for (let c = 0; c < channels; c++) sample += input.getChannelData(c)[i];
    sample = Math.max(-1, Math.min(1, sample / channels));
    fraction += targetRate;
    while (fraction >= sourceRate) {
      fraction -= sourceRate;
      const value = sample < 0 ? sample * 0x8000 : sample * 0x7fff;
      samples[written++] = Math.round(value);
    }
  }
  return { pcm: samples.slice(0, written), fraction };
}

let recordingStarting = false;
let recordingCancelRequested = false;

function toggleRecording() {
  if (PU.recording) {
    stopRecording();
    return;
  }
  if (recordingStarting) {
    recordingCancelRequested = true;
    return;
  }
  startRecording();
}

async function startRecording() {
  if (!navigator.mediaDevices || !navigator.mediaDevices.getUserMedia) {
    showNotice("This browser cannot record audio.");
    return;
  }
  if (PU.recording || recordingStarting) return;
  recordingStarting = true;
  recordingCancelRequested = false;
  let stream = null;
  try {
    stream = await navigator.mediaDevices.getUserMedia({ audio: true });
    if (recordingCancelRequested) {
      stream.getTracks().forEach((track) => track.stop());
      return;
    }
    const AudioContextClass = window.AudioContext || window.webkitAudioContext;
    if (!AudioContextClass) {
      showNotice("This browser cannot record audio.");
      return;
    }
    const context = new AudioContextClass();
    const source = context.createMediaStreamSource(stream);
    const processor = context.createScriptProcessor(4096, 1, 1);
    const state = { pcmChunks: [], generated: 0, fraction: 0 };
    processor.onaudioprocess = (event) => {
      const resampled = downmixToMono(event.inputBuffer, VOICE_SAMPLE_RATE,
                                      context.sampleRate, state.fraction);
      state.fraction = resampled.fraction;
      state.pcmChunks.push(new Uint8Array(resampled.pcm.buffer));
      state.generated += resampled.pcm.byteLength;
    };
    source.connect(processor);
    processor.connect(context.destination);
    PU.recordingSession = { stream, context, source, processor, state };
    PU.recording = true;
    renderMicButton();
  } catch (error) {
    if (stream) stream.getTracks().forEach((track) => track.stop());
    showNotice("Could not start recording: " + (error && error.message ? error.message : String(error)));
  } finally {
    recordingStarting = false;
    recordingCancelRequested = false;
  }
}

async function stopRecording() {
  const session = PU.recordingSession;
  if (!session || !PU.recording) return;
  PU.recording = false;
  renderMicButton();
  const { stream, context, source, processor, state } = session;
  PU.recordingSession = null;
  source.disconnect();
  processor.disconnect();
  processor.onaudioprocess = null;
  try {
    await context.close();
  } finally {
    stream.getTracks().forEach((track) => track.stop());
  }
  try {
    const pcm = new Uint8Array(state.generated);
    let offset = 0;
    for (const chunk of state.pcmChunks) {
      pcm.set(new Uint8Array(chunk.buffer, chunk.byteOffset, chunk.byteLength), offset);
      offset += chunk.byteLength;
    }
    if (pcm.length === 0) return;
    const body = await postAudio("/api/transcribe", wrapPcmAsWav(pcm, VOICE_SAMPLE_RATE));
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
  }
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
