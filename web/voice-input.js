// SPDX-License-Identifier: GPL-3.0-only
// The microphone as a way of typing.
//
// What recognition produces is a string, and a string is already the composer's whole vocabulary:
// it goes into the field and then through the same `sendMessage` an typed sentence does. Nothing
// about the conversation, the wire, or the store changes, because the sentence that reaches them
// is the same sentence. A recording uploaded as audio would change all three, and the model would
// be handed bytes it cannot read -- so there is no audio here to store, only words.
//
// The browser does the listening. `SpeechRecognition` is Chrome and Edge's own, cloud-backed
// there; Firefox has none, and Safari's is uneven. Where it is absent the button is never shown,
// so an unsupported browser is missing a control rather than carrying a broken one.

"use strict";

// What the recogniser appends to while the button is held down. A run starts from an empty
// string, so the words that land in the field are the ones spoken into this press and nothing
// that was already half written.
PU.speech = { recognition: null, listening: false, typed: "" };

function speechRecognitionCtor() {
  return window.SpeechRecognition || window.webkitSpeechRecognition || null;
}

function renderMicButton() {
  const mic = document.getElementById("voice");
  if (!mic) return;
  const listening = PU.speech.listening;
  mic.classList.toggle("listening", listening);
  mic.setAttribute("aria-pressed", String(listening));
  mic.setAttribute("aria-label", listening ? "Listening, press to stop" : "Dictate a message");
  mic.title = listening ? "Listening…" : "Dictate (hold the browser's own microphone)";
}

// `onBar` is set only once a sentence has landed, so a refusal can say what went wrong. The bar
// is the right place for it: it is about the page's own microphone, not about the conversation,
// and a remark in the transcript would read as something the model said.
function speechFailed(reason) {
  if (typeof showNotice === "function") showNotice(`Dictation: ${reason}`);
}

function stopListening() {
  if (!PU.speech.recognition) return;
  // `stop` rather than `abort`: the words already spoken are the ones the reader wants, and the
  // tail of a sentence is still part of it.
  PU.speech.recognition.stop();
}

// What a runner of recognition does between the press and the words. Each is the recogniser's
// own event turned into the two things the composer understands: the field's text and the
// button's state.
function startListening() {
  const Ctor = speechRecognitionCtor();
  if (!Ctor) return;
  // A press that starts a new dictation ends the previous one, so a second press is never a
  // second recogniser writing into the same field.
  if (PU.speech.recognition) stopListening();

  const recognition = new Ctor();
  // One result per phrase rather than one per word: `interimResults` off means the field is
  // written when a phrase is finished, and a sentence is not spelled into the box letter by
  // letter as the reader sees it.
  recognition.interimResults = false;
  recognition.continuous = false;
  recognition.lang = navigator.language || "en-US";

  const input = PU.composer.inputEl;
  // The field's contents when the press began, captured once: every result appends to this and
  // not to what the field holds at the moment the result arrives, or a phrase would be joined to
  // itself.
  const before = input ? input.value : "";

  recognition.onresult = (event) => {
    let heard = "";
    for (let i = event.resultIndex; i < event.results.length; i += 1) {
      if (event.results[i].isFinal) heard += event.results[i][0].transcript;
    }
    heard = heard.trim();
    if (!heard || !input) return;
    // A space between the words already there and the spoken ones, because the recogniser hands
    // back a phrase without the pause that preceded it.
    const gap = before && !/\s$/.test(before) ? " " : "";
    input.value = `${before}${gap}${heard}`;
    input.selectionStart = input.value.length;
    input.selectionEnd = input.value.length;
    resizeComposerInput();
  };
  recognition.onerror = (event) => {
    // `no-speech` is a press that heard nothing, which is not a failure worth a remark: the
    // reader pressed, nothing was said, and the field is exactly as it was.
    if (event.error && event.error !== "no-speech" && event.error !== "aborted") {
      speechFailed(event.error === "not-allowed" ? "the browser is not allowed to use the microphone" : event.error);
    }
  };
  // Every way out ends here: a phrase finishing, a refusal, or a stop. The recogniser is dropped
  // rather than reused, because a `SpeechRecognition` that ended is not one to start again.
  recognition.onend = () => {
    PU.speech.recognition = null;
    PU.speech.listening = false;
    renderMicButton();
  };

  PU.speech.recognition = recognition;
  PU.speech.listening = true;
  renderMicButton();
  try {
    recognition.start();
  } catch (error) {
    // `start` refuses on a recogniser that is already running. That is the press saying "start"
    // twice, so the second press becomes a stop rather than an error.
    speechFailed(error.message);
    stopListening();
  }
}

function installVoiceInput() {
  const mic = document.getElementById("voice");
  if (!mic) return;
  // No recogniser means no button: a control that cannot work is worse than an absent one.
  if (!speechRecognitionCtor()) {
    mic.remove();
    return;
  }
  mic.addEventListener("click", () => {
    if (PU.speech.listening) {
      stopListening();
      return;
    }
    startListening();
  });
  renderMicButton();
}
