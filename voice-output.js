// SPDX-License-Identifier: GPL-3.0-only

"use strict";

PU.speechOut = { audio: null, button: null };

function stopSpeaking() {
  if (PU.speechOut.audio) {
    PU.speechOut.audio.pause();
    PU.speechOut.audio = null;
  }
  if (PU.speechOut.button) {
    PU.speechOut.button.classList.remove("playing");
    PU.speechOut.button.disabled = false;
    PU.speechOut.button = null;
  }
}

async function speakMessage(text, button) {
  const wasThis = PU.speechOut.button === button && PU.speechOut.audio !== null;
  stopSpeaking();
  if (wasThis || !text) return;
  PU.speechOut.button = button;
  button.disabled = true;
  button.classList.add("synthesizing");
  try {
    const res = await fetch(PU.self.origin + "/api/speech", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ text }),
    });
    if (!res.ok) throw new Error((await res.text()) || `HTTP ${res.status}`);
    PU.speechOut.audio = new Audio(URL.createObjectURL(await res.blob()));
    PU.speechOut.audio.onended = stopSpeaking;
    button.classList.remove("synthesizing");
    button.classList.add("playing");
    await PU.speechOut.audio.play();
  } catch (err) {
    stopSpeaking();
    if (typeof showNotice === "function") showNotice(`Speech: ${err.message || err}`);
  }
}
