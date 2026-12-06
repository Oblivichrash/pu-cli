// SPDX-License-Identifier: GPL-3.0-only
// The microphone as a way of typing.
//
// What goes into the field is a string, and a string is already the composer's whole vocabulary:
// the transcript goes into the field and then through the same `sendMessage` a typed sentence
// does. Nothing about the conversation, the protocol, or the store changes, because the sentence
// that reaches them is the same sentence. The recording is only the spelling: it is posted to
// `/api/transcribe` and dropped, and the model is never handed audio it would have to read.
//
// The listening is done by the model server behind `pu serve`, not by the browser. The browser's
// own `SpeechRecognition` is Chrome and Edge's, cloud-backed there -- it would send the reader's
// voice to Google, which is not a thing a page attached to a local server should do behind their
// back. So the page records and the endpoint transcribes; where the endpoint has no audio model
// loaded the button is removed rather than routed somewhere else.
//
// `MediaRecorder` would be the obvious recorder and is the wrong one: it produces webm/opus, and
// what the server reads is wav, mp3 or flac. So the page assembles PCM itself, which also lets
// it downsample to the 16 kHz the model's front end expects rather than paying to upload samples
// it will discard.

"use strict";

PU.speech = { recorder: null, listening: false };

// 16 kHz mono 16-bit is what the server's own reference recordings use, and what the model's
// front end resamples to anyway. Recording wider and letting the far side narrow it would spend
// three times the upload on samples that never reach the model.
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

// The bar is the right place for a refusal: it is about the microphone, not the conversation,
// and a remark in the transcript would read as something the model said.
function speechFailed(reason) {
  if (typeof showNotice === "function") showNotice(`Dictation: ${reason}`);
}

// A RIFF header in front of the samples. The server guesses a container from the file name, so
// the bytes have to be the container that name states; `audio/wav` over a body that is not a
// wave file is the one way to make an upload fail on the far side rather than here.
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
    // Clamped before scaling: a loud sample that overflows int16 wraps to the opposite sign and
    // becomes a click, which the model hears as a consonant.
    const s = Math.max(-1, Math.min(1, samples[i]));
    view.setInt16(44 + i * 2, s < 0 ? s * 0x8000 : s * 0x7fff, true);
  }
  return bytes;
}

// A recorder is an audio graph this page opens on a press and closes on a stop: microphone to
// resampler to a buffer of samples. `ScriptProcessorNode` is deprecated but is the only node
// that receives frames on the main thread without a second file to serve, and what deprecated it
// does not make that trade any better for a clip of a few seconds.
async function openRecorder() {
  const stream = await navigator.mediaDevices.getUserMedia({ audio: true });
  // The browser's own rate is wherever the device runs; everything below works in that rate and
  // leaves the conversion to the end, where the whole clip is known.
  const context = new AudioContext();
  const source = context.createMediaStreamSource(stream);
  const node = context.createScriptProcessor(4096, 1, 1);

  const chunks = [];
  node.onaudioprocess = (event) => {
    chunks.push(new Float32Array(event.inputBuffer.getChannelData(0)));
  };
  source.connect(node);
  // The node only runs while it is attached to the destination. It writes nothing there: the
  // gain below is zero, so connecting it costs a graph edge and not a feedback loop.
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
      // Closed rather than left running: an open context holds the device and keeps a phone's
      // microphone light on after the press is over.
      context.close();
      return { chunks, rate: context.sampleRate };
    },
  };
}

// Sums a whole clip down to the 16 kHz the server reads. Box filter over the ratio rather than
// a linear interpolation of two neighbours: when narrowing by a factor this does not divide
// evenly the samples being discarded hold as much of the signal as the two that straddle the
// split, and dropping them aliases high frequencies into the band the model listens to.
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

// Where the words go: the field, exactly as the browser recogniser's text went in before. A space
// between what was already there and the new words, because the transcript arrives without the
// pause that came before it.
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
  // Under a tenth of a second is a press rather than a sentence, and the round trip would cost
  // more than the answer is worth.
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
    // The endpoint in force cannot transcribe at all. That is not something a retry fixes and not
    // something the reader can act on mid-sentence, so the button goes: a control whose every
    // press ends in the same notice is worse than an absent one.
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
    // `NotAllowedError` is the reader saying no, or a page served over plain HTTP from a machine
    // that is not this one: the microphone needs a secure context, which `localhost` is and a
    // LAN address is not. Both are worth one sentence and no retry.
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

// Asked once, at load, and again nowhere. The question is whether the endpoint in force has an
// audio model, which is a fact about the model and not about this page, so a server that changes
// its model while the page is open is a reload rather than a live answer.
async function transcribesHere() {
  try {
    // A fraction of a second of silence, not an empty body: the route refuses an empty upload
    // before it asks the endpoint anything, so a body that is empty here would answer 400 for
    // every vendor and the probe would never see the 501 it is asking about. Four frames is
    // enough to be a file and short enough not to matter.
    await apiJson("/api/transcribe", {
      method: "POST",
      headers: { "Content-Type": "audio/wav" },
      body: waveFile(new Float32Array(160)),
    });
    return true;
  } catch (error) {
    // 501 is the endpoint saying it has no audio model. A 404 means the route is not there at
    // all, which for a page the server itself served is a server too old to have it.
    return error.status !== 404 && error.status !== 501;
  }
}

function installVoiceInput() {
  const mic = document.getElementById("voice");
  if (!mic) return;
  mic.addEventListener("click", () => {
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
    // A probe that could not reach the server is not an answer either way: the button stays, and
    // the press will say what went wrong.
    .catch(() => {});
}
