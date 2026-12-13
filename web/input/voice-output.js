// SPDX-License-Identifier: GPL-3.0-only

"use strict";

PU.voiceOut = { enabled: false, audio: null };

function renderSpeakerButton() {
  const speaker = document.getElementById("speaker");
  if (!speaker) return;
  speaker.classList.toggle("on", PU.voiceOut.enabled);
  speaker.setAttribute("aria-pressed", String(PU.voiceOut.enabled));
  speaker.title = PU.voiceOut.enabled ? "Voice replies on" : "Read replies aloud";
}

function toggleVoiceOut() {
  PU.voiceOut.enabled = !PU.voiceOut.enabled;
  if (!PU.voiceOut.enabled && PU.voiceOut.audio) {
    PU.voiceOut.audio.pause();
    PU.voiceOut.audio = null;
  }
  renderSpeakerButton();
}

async function speakReply(blocks) {
  if (!PU.voiceOut.enabled) return;
  const text = (blocks || [])
    .filter((b) => b.kind === "text" && b.text)
    .map((b) => b.text)
    .join("\n")
    .trim();
  if (!text) return;
  try {
    const res = await fetch(PU.self.origin + "/api/speech", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ text }),
    });
    if (!res.ok) throw new Error((await res.text()) || `HTTP ${res.status}`);
    if (PU.voiceOut.audio) PU.voiceOut.audio.pause();
    PU.voiceOut.audio = new Audio(URL.createObjectURL(await res.blob()));
    await PU.voiceOut.audio.play();
  } catch (err) {
    if (typeof showNotice === "function") showNotice(`Speech: ${err.message || err}`);
  }
}

function installVoiceOutput() {
  const speaker = document.getElementById("speaker");
  if (!speaker) return;
  speaker.addEventListener("click", toggleVoiceOut);
  renderSpeakerButton();
}
