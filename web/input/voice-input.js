// SPDX-License-Identifier: GPL-3.0-only

"use strict";

PU.speech = { recorder: null, listening: false };

const SPEECH_RATE = 16000;

function renderMicButton() {
  const mic = document.getElementById("voice");
  if (!mic) return;
  const listening = PU.speech.listening;
  mic.classList.toggle("listening", listening);
  mic.setAttribute("aria-pressed", String(listening));
  mic.setAttribute("aria-label", listening ? "Listening, press to stop" : "Dictate a message");
  mic.title = listening ? "Listening…" : "Dictate";
}

function speechFailed(reason) {
  if (typeof showNotice === "function") showNotice(`Dictation: ${reason}`);
}

function waveFile(samples) {
  const bytes = new ArrayBuffer(44 + samples.length * 2);
  const view = new DataView(bytes);
  const ascii = (offset, text) => {
    for (let i = 0; i < text.length; i += 1) view.setUint8(offset + i, text.charCodeAt(i));
  };
  ascii(0, "RIFF");
  view.setUint32(4, 36 + samples.length * 2, true);
  ascii(8, "WAVE");
  ascii(12, "fmt ");
  view.setUint32(16, 16, true); // The size of this chunk, fixed for PCM.
  view.setUint16(20, 1, true); // Uncompressed.
  view.setUint16(22, 1, true); // One channel: a microphone is one.
  view.setUint32(24, SPEECH_RATE, true);
  view.setUint32(28, SPEECH_RATE * 2, true); // Bytes per second.
  view.setUint16(32, 2, true); // Bytes per frame.
  view.setUint16(34, 16, true); // Bits per sample.
  ascii(36, "data");
  view.setUint32(40, samples.length * 2, true);
  for (let i = 0; i < samples.length; i += 1) {
    const s = Math.max(-1, Math.min(1, samples[i]));
    view.setInt16(44 + i * 2, s < 0 ? s * 0x8000 : s * 0x7fff, true);
  }
  return bytes;
}

async function openRecorder() {
  const stream = await navigator.mediaDevices.getUserMedia({ audio: true });
  const context = new AudioContext();
  const source = context.createMediaStreamSource(stream);
  const node = context.createScriptProcessor(4096, 1, 1);

  const chunks = [];
  node.onaudioprocess = (event) => {
    chunks.push(new Float32Array(event.inputBuffer.getChannelData(0)));
  };
  source.connect(node);
  const silence = context.createGain();
  silence.gain.value = 0;
  node.connect(silence);
  silence.connect(context.destination);

  return {
    stop() {
      node.onaudioprocess = null;
      source.disconnect();
      node.disconnect();
      silence.disconnect();
      stream.getTracks().forEach((track) => track.stop());
      context.close();
      return { chunks, rate: context.sampleRate };
    },
  };
}

function downsample(chunks, from) {
  const total = chunks.reduce((n, chunk) => n + chunk.length, 0);
  const flat = new Float32Array(total);
  let at = 0;
  for (const chunk of chunks) {
    flat.set(chunk, at);
    at += chunk.length;
  }
  if (from === SPEECH_RATE) return flat;
  const ratio = from / SPEECH_RATE;
  const out = new Float32Array(Math.floor(total / ratio));
  for (let i = 0; i < out.length; i += 1) {
    const start = Math.floor(i * ratio);
    const end = Math.min(total, Math.floor((i + 1) * ratio));
    let sum = 0;
    for (let j = start; j < end; j += 1) sum += flat[j];
    out[i] = end > start ? sum / (end - start) : 0;
  }
  return out;
}

function insertTranscript(text) {
  const input = PU.composer.inputEl;
  if (!input || !text) return;
  const before = input.value;
  const gap = before && !/\s$/.test(before) ? " " : "";
  input.value = `${before}${gap}${text}`;
  input.selectionStart = input.value.length;
  input.selectionEnd = input.value.length;
  resizeComposerInput();
}

async function stopListening() {
  const recorder = PU.speech.recorder;
  if (!recorder) return;
  PU.speech.recorder = null;
  PU.speech.listening = false;
  renderMicButton();

  let chunks;
  let rate;
  try {
    ({ chunks, rate } = recorder.stop());
  } catch (error) {
    speechFailed(error.message);
    return;
  }
  const samples = downsample(chunks, rate);
  if (samples.length < SPEECH_RATE / 10) return;

  try {
    const language = encodeURIComponent(navigator.language || "");
    const answer = await apiJson(`/api/transcribe?language=${language}`, {
      method: "POST",
      headers: { "Content-Type": "audio/wav" },
      body: waveFile(samples),
    });
    insertTranscript(answer.text);
  } catch (error) {
    if (error.status === 501 || error.status === 404) {
      removeMicButton();
      speechFailed("this endpoint has no audio model loaded");
      return;
    }
    speechFailed(error.message || "the server could not hear that");
  }
}

async function startListening() {
  if (PU.speech.recorder) return;
  try {
    PU.speech.recorder = await openRecorder();
  } catch (error) {
    speechFailed(
      error && error.name === "NotAllowedError"
        ? "the microphone is not available here (it needs permission and a secure context)"
        : (error && error.message) || "could not open the microphone",
    );
    return;
  }
  PU.speech.listening = true;
  renderMicButton();
}

function removeMicButton() {
  const mic = document.getElementById("voice");
  if (mic) mic.remove();
}

async function transcribesHere() {
  try {
    await apiJson("/api/transcribe", {
      method: "POST",
      headers: { "Content-Type": "audio/wav" },
      body: waveFile(new Float32Array(160)),
    });
    return true;
  } catch (error) {
    return error.status !== 404 && error.status !== 501;
  }
}

function installVoiceInput() {
  const mic = document.getElementById("voice");
  if (!mic) return;
  mic.addEventListener("click", () => {
    if (typeof realtimeActive === "function" && realtimeActive()) {
      toggleRealtimeMic();
      return;
    }
    if (PU.speech.listening) {
      stopListening();
      return;
    }
    startListening();
  });
  renderMicButton();

  if (!navigator.mediaDevices || !navigator.mediaDevices.getUserMedia || typeof AudioContext === "undefined") {
    removeMicButton();
    return;
  }
  transcribesHere()
    .then((yes) => {
      if (!yes) removeMicButton();
    })
    .catch(() => {});
}
