// SPDX-License-Identifier: GPL-3.0-only

"use strict";

const MAX_BUSY_RETRIES = 2;

const CONTEXT_WINDOWS = {};

const SELF = {
  origin: window.location.origin,
  name: "",
};

const PU = {
  ws: null,
  self: SELF,
  others: [],
  othersRestricted: null,
  announce: () => {},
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
  loadHistGen: 0,

  chainLength: 0,
  editing: null,
  currentAssistantBlocks: [],
  currentAssistantEl: null,
  vendorShown: "",
  vendorRoutes: {},
  vendorDefaultProtocols: {},
  protocolShown: "",
  endpointProtocolShown: "",
  endpointModelShown: "",
  modelTyped: false,
  endpointAddressShown: "",
  endpointParamsShown: {
    temperature: null,
    max_tokens: null,
    top_p: null,
    seed: null,
    context_window: null,
  },
  lastTurnPrompt: null,
  lastTurnLine: "",
  lastTurnCached: null,
  usageTotal: null,

  composer: {
    composing: false,
    inputEl: null,
    sendBtn: null,
    messagesEl: null,
    vendorSelect: null,
    protocolSelect: null,
    settings: [],
    settingsRows: null,
    settingsReset: null,
  },
};

function siblingOrigin(port) {
  const scheme = window.location.protocol === "https:" ? "https" : "http";
  return `${scheme}://${window.location.hostname}:${port}`;
}

function setOthers({ servers, restricted }) {
  if (servers !== undefined) PU.others = Array.isArray(servers) ? servers : [];
  if (restricted !== undefined) PU.othersRestricted = restricted || null;
}

function setSelf({ origin, name }) {
  if (origin !== undefined) PU.self.origin = origin || window.location.origin;
  if (name !== undefined) PU.self.name = name || "";
}

function setConnectionState(state) {
  if (state === PU.connState) return;
  const dot = document.getElementById("conn-dot");
  const text = state === "online" ? "Connected"
    : (state === "offline" ? "Disconnected" : "Reconnecting…");
  if (dot) {
    dot.className = "conn-dot " + state;
    dot.title = PU.self.name ? `${text} — ${PU.self.name}` : text;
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

function contextWindowKey(vendor, model) {
  return `${vendor || ""} · ${model || ""}`;
}

function contextWindowFor(vendor, model) {
  return CONTEXT_WINDOWS[contextWindowKey(vendor, model)] || null;
}

function setContextWindow(vendor, model, window) {
  const key = contextWindowKey(vendor, model);
  if (Number.isFinite(window) && window > 0) {
    CONTEXT_WINDOWS[key] = window;
  } else {
    delete CONTEXT_WINDOWS[key];
  }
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
