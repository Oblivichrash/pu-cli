// SPDX-License-Identifier: GPL-3.0-only

"use strict";

PU.realtime = {
  ws: null,
  active: false,
  recording: false,
  micCtx: null,
  micStream: null,
  micSource: null,
  micProcessor: null,
  playCtx: null,
  playNextAt: 0,
};

function realtimeActive() {
  return PU.realtime.active;
}

function renderRealtimeButton() {
  const button = document.getElementById("realtime");
  if (!button) return;
  button.classList.toggle("on", PU.realtime.active);
  button.setAttribute("aria-pressed", String(PU.realtime.active));
  button.title = PU.realtime.active ? "Voice mode on -- the mic button talks to the model" : "Voice mode: talk with the model directly";
}

function toggleRealtime() {
  if (PU.realtime.active) stopRealtime(); else startRealtime();
}

function startRealtime() {
  if (PU.realtime.ws) return;
  const proto = location.protocol === "https:" ? "wss://" : "ws://";
  const ws = new WebSocket(proto + location.host + "/v1/realtime");
  PU.realtime.ws = ws;
  ws.onopen = () => {
    PU.realtime.active = true;
    renderRealtimeButton();
    sendRealtime({type: "session.update",
                  session: {output_modalities: ["text", "audio"]}});
  };
  ws.onmessage = (m) => {
    let ev = null;
    try { ev = JSON.parse(m.data); } catch (_) { return; }
    handleRealtimeEvent(ev);
  };
  ws.onclose = () => {
    const was = PU.realtime.active;
    PU.realtime.ws = null;
    PU.realtime.active = false;
    stopRealtimeCapture(false);
    renderRealtimeButton();
    if (was && typeof showNotice === "function") showNotice("Voice mode ended.");
  };
}

function stopRealtime() {
  if (PU.realtime.ws) {
    try { PU.realtime.ws.close(); } catch (_) {}
  }
  PU.realtime.ws = null;
  PU.realtime.active = false;
  stopRealtimeCapture(false);
  renderRealtimeButton();
}

function sendRealtime(event) {
  if (PU.realtime.ws && PU.realtime.ws.readyState === WebSocket.OPEN) {
    PU.realtime.ws.send(JSON.stringify(event));
  }
}

function handleRealtimeEvent(ev) {
  const type = ev.type || "";
  if (type === "error") {
    if (typeof showNotice === "function") showNotice("Realtime: " + (ev.message || "server error"));
    return;
  }
  if (type === "approval_ask") {
    if (typeof showApprovalBar === "function") {
      showApprovalBar((ev.payload || {}).command || "");
    }
    return;
  }
  if (type === "response.output_item.added") {
    const item = ev.item || {};
    if (item.type === "message" && item.role === "assistant") {
      startAssistantMessage();
      applyCurrentFrame("block_start", {kind: "text", id: "rt-text"});
    }
    return;
  }
  if (type === "response.output_text.delta") {
    applyCurrentFrame("block_delta", {id: "rt-text", text: ev.delta || ""});
    return;
  }
  if (type === "response.output_item.done") {
    const item = ev.item || {};
    if (item.type === "message") applyCurrentFrame("block_end", {id: "rt-text"});
    return;
  }
  if (type === "response.output_audio.delta") {
    playRealtimeAudio(ev.delta || "");
    return;
  }
  if (type === "realtime.user_transcript") {
    const text = ev.text || "";
    if (text && typeof createMessage === "function") {
      createMessage("user", [{id: newBlockId("text"), kind: "text", text, children: []}]);
    }
    return;
  }
  if (type === "response.done") {
    finishAssistantMessage();
    return;
  }
}

function toggleRealtimeMic() {
  if (PU.realtime.recording) stopRealtimeCapture(true); else startRealtimeCapture();
}

async function startRealtimeCapture() {
  let stream;
  try {
    stream = await navigator.mediaDevices.getUserMedia({audio: {channelCount: 1, echoCancellation: true}});
  } catch (err) {
    if (typeof showNotice === "function") showNotice("Microphone: " + err.message);
    return;
  }
  PU.realtime.micStream = stream;
  const ctx = new AudioContext({sampleRate: 16000});
  PU.realtime.micCtx = ctx;
  const source = ctx.createMediaStreamSource(stream);
  const processor = ctx.createScriptProcessor(4096, 1, 1);
  const silent = ctx.createGain();
  silent.gain.value = 0;
  PU.realtime.micSource = source;
  PU.realtime.micProcessor = processor;
  processor.onaudioprocess = (e) => {
    if (!PU.realtime.recording) return;
    const samples = e.inputBuffer.getChannelData(0);
    const pcm = new Int16Array(samples.length);
    for (let i = 0; i < samples.length; i += 1) {
      const v = Math.max(-1, Math.min(1, samples[i]));
      pcm[i] = v < 0 ? v * 0x8000 : v * 0x7FFF;
    }
    sendRealtime({type: "input_audio_buffer.append",
                  audio: base64OfBytes(pcm.buffer)});
  };
  source.connect(processor);
  processor.connect(silent);
  silent.connect(ctx.destination);
  PU.realtime.recording = true;
  renderMicState();
}

function stopRealtimeCapture(commit) {
  PU.realtime.recording = false;
  if (PU.realtime.processor) { PU.realtime.processor.disconnect(); PU.realtime.processor = null; }
  if (PU.realtime.micSource) { PU.realtime.micSource.disconnect(); PU.realtime.micSource = null; }
  if (PU.realtime.micCtx) { PU.realtime.micCtx.close(); PU.realtime.micCtx = null; }
  if (PU.realtime.micStream) { PU.realtime.micStream.getTracks().forEach((t) => t.stop()); PU.realtime.micStream = null; }
  renderMicState();
  if (commit) {
    sendRealtime({type: "input_audio_buffer.commit"});
    sendRealtime({type: "response.create"});
  }
}

function renderMicState() {
  const mic = document.getElementById("voice");
  if (!mic) return;
  mic.classList.toggle("listening", PU.realtime.recording);
}

function playRealtimeAudio(b64) {
  if (!PU.realtime.playCtx) PU.realtime.playCtx = new AudioContext({sampleRate: 24000});
  const ctx = PU.realtime.playCtx;
  if (ctx.state === "suspended") ctx.resume();
  const bin = atob(b64);
  const pcm = new Int16Array(bin.length / 2);
  for (let i = 0; i < pcm.length; i += 1) {
    pcm[i] = bin.charCodeAt(2 * i) | (bin.charCodeAt(2 * i + 1) << 8);
  }
  const buffer = ctx.createBuffer(1, pcm.length, 24000);
  buffer.copyToChannel(new Float32Array(pcm.length).map((_, i) => pcm[i] / 32768), 0);
  const source = ctx.createBufferSource();
  source.buffer = buffer;
  source.connect(ctx.destination);
  const startAt = Math.max(ctx.currentTime + 0.02, PU.realtime.playNextAt);
  source.start(startAt);
  PU.realtime.playNextAt = startAt + buffer.duration;
}

function stopRealtimePlayback() {
  PU.realtime.playNextAt = 0;
}

function base64OfBytes(buffer) {
  const bytes = new Uint8Array(buffer);
  let text = "";
  for (let i = 0; i < bytes.length; i += 1) text += String.fromCharCode(bytes[i]);
  return btoa(text);
}

function installRealtime() {
  const button = document.getElementById("realtime");
  if (!button) return;
  button.addEventListener("click", toggleRealtime);
  renderRealtimeButton();
}
