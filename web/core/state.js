// SPDX-License-Identifier: GPL-3.0-only

"use strict";

const MAX_BUSY_RETRIES = 2;

const PU = {
  sessionContextWindow: 8192,
  ws: null,
  self: { origin: window.location.origin },
  isStreaming: false,
  stopRequested: false,
  reconnectAttempts: 0,
  reconnectTimer: null,
  connState: "connecting",
  replyLostToDisconnect: false,
  busyRefusals: 0,
  watchdogTimer: null,
  watchdogToolGrace: false,
  supersededSocket: null,
  historyLoaded: false,

  chainLength: 0,
  editing: null,
  currentAssistantBlocks: [],
  currentAssistantEl: null,
  productShown: "",
  productRoutes: {},
  productDefaultProtocols: {},
  modelCache: new Map(),
  cataloguePending: new Map(),
  protocolShown: "",
  modelBindingModelShown: "",
  modelTyped: false,
  modelLoadSeq: 0,
  reasoningChoiceTouched: false,
  modelBindingParamsShown: {
    temperature: null,
    max_tokens: null,
    top_p: null,
    frequency_penalty: null,
    presence_penalty: null,
    seed: null,
    context_window: null,
  },
  lastTurnPrompt: null,

  transcriptionAvailable: false,
  attachments: [],
  attachKinds: [],
  recording: false,
  recordingSession: null,

  composer: {
    composing: false,
    inputEl: null,
    sendBtn: null,
    messagesEl: null,
    productSelect: null,
    protocolSelect: null,
  },
};

function setConnectionState(state) {
  if (state === PU.connState) return;
  const dot = document.getElementById("conn-dot");
  const text = state === "online" ? "Connected"
    : (state === "offline" ? "Disconnected" : "Reconnecting…");
  if (dot) {
    dot.className = "conn-dot " + state;
    dot.title = text;
  }
  const label = document.getElementById("conn-text");
  if (label) label.textContent = text;
  if (state === "offline" && PU.connState === "online" && PU.replyLostToDisconnect) {
    showNotice("Disconnected; the reply in progress was stopped and is not kept.");
  }
  if (state === "online" && PU.connState === "offline") hideNotice();
  PU.replyLostToDisconnect = false;
  PU.connState = state;
}

function setContextWindow(product, model, window) {
  const shownProduct = product || PU.productShown;
  const route = modelQueryRoute(shownProduct);
  const catalogue = modelEntryFor(shownProduct, route)
    || modelEntryFor(PU.productShown, PU.protocolShown);
  const listed = catalogue && catalogue.capabilities
    ? Number(catalogue.capabilities.max_input_tokens) : NaN;
  const chosen = Number(window);
  const value = Number.isFinite(listed) && listed > 0 ? listed
    : (Number.isFinite(chosen) && chosen > 0 ? chosen : 8192);
  PU.sessionContextWindow = value;
  const placeholderInput = document.getElementById("md-context-window");
  if (placeholderInput) placeholderInput.placeholder = String(value);
  const holder = placeholderInput ? placeholderInput.closest(".field") : null;
  const fieldNote = holder ? holder.querySelector(".field-note") : null;
  if (!fieldNote) return;
  if (Number.isFinite(listed) && listed > 0) fieldNote.textContent = "Catalogue";
  else if (Number.isFinite(chosen) && chosen > 0) fieldNote.textContent = "agents.json";
  else fieldNote.textContent = "Fallback: 8192";
}

function createSystemMessage(text) {
  const el = document.createElement("div");
  el.className = "msg system";
  el.textContent = text;
  PU.composer.messagesEl.appendChild(el);
  return el;
}

function isAtBottom() {
  const el = PU.composer.messagesEl;
  return el.scrollHeight - el.scrollTop - el.clientHeight < 10;
}

function scrollToBottom() {
  const el = PU.composer.messagesEl;
  el.scrollTop = el.scrollHeight;
}
