// SPDX-License-Identifier: GPL-3.0-only

"use strict";

const WATCHDOG_STREAM_MS = 60000;
const WATCHDOG_TOOL_MS = 300000;

function pageClientId() {
  const key = "pu-client-id";
  let id = null;
  try {
    id = window.sessionStorage.getItem(key);
  } catch (_) {}
  if (!id) {
    id = Math.random().toString(36).slice(2) + Date.now().toString(36);
    try {
      window.sessionStorage.setItem(key, id);
    } catch (_) {}
  }
  return id;
}

function sendFrame(type, payload) {
  if (!PU.ws || PU.ws.readyState !== WebSocket.OPEN) return false;
  PU.ws.send(JSON.stringify(payload === undefined ? { type } : { type, payload }));
  return true;
}

function scheduleReconnect() {
  if (PU.reconnectTimer) return;
  const delay = Math.min(500 * 2 ** PU.reconnectAttempts, 8000);
  PU.reconnectAttempts += 1;
  PU.reconnectTimer = setTimeout(() => {
    PU.reconnectTimer = null;
    connectWebSocket();
  }, delay);
}

function handleBusy(payload) {
  PU.busyRefusals += 1;
  const reason = (payload && payload.text) || "This session is already open in another page.";
  showNotice(PU.busyRefusals > MAX_BUSY_RETRIES
      ? reason + " Reload this page once it is free."
      : reason + " Trying again…");
}

function blocksHaveRunningTool(blocks) {
  return (blocks || []).some((block) => {
    if (block.kind === BLOCK_TYPES.TOOL && block.status === "running") return true;
    return blocksHaveRunningTool(block.children);
  });
}

function toolIsRunning() {
  return blocksHaveRunningTool(PU.currentAssistantBlocks);
}

function clearWatchdog() {
  clearTimeout(PU.watchdogTimer);
  PU.watchdogTimer = null;
  PU.watchdogToolGrace = false;
}

function armWatchdog() {
  clearWatchdog();
  PU.watchdogTimer = setTimeout(onWatchdogElapsed, WATCHDOG_STREAM_MS);
}

function onWatchdogElapsed() {
  PU.watchdogTimer = null;
  if (!PU.isStreaming) return;
  if (toolIsRunning() && !PU.watchdogToolGrace) {
    PU.watchdogToolGrace = true;
    PU.watchdogTimer = setTimeout(onWatchdogElapsed, WATCHDOG_TOOL_MS);
    return;
  }
  reopenSilentSocket();
}

function reopenSilentSocket() {
  PU.watchdogTimer = null;
  PU.watchdogToolGrace = false;
  if (!PU.isStreaming) return;
  releaseSupersededSocket();
  const stale = PU.ws;
  PU.ws = null;
  if (stale) {
    PU.supersededSocket = stale;
    stale.onopen = null;
    stale.onerror = null;
    stale.onclose = () => {
      if (PU.supersededSocket === stale) PU.supersededSocket = null;
    };
  }
  PU.reconnectAttempts = 0;
  connectWebSocket();
}

function releaseSupersededSocket() {
  const stale = PU.supersededSocket;
  PU.supersededSocket = null;
  if (!stale) return;
  stale.onmessage = null;
  stale.onclose = null;
  stale.close();
}

function handleDone(payload) {
  const replyBlocks = PU.currentAssistantBlocks;
  if (PU.currentAssistantEl) {
    if (PU.currentAssistantBlocks.length === 0) {
      removeCurrentAssistantMessage();
      createSystemMessage("The reply came back empty. Try rephrasing, or check the endpoint.");
    } else {
      finishAssistantMessage();
    }
  }
  clearWatchdog();
  releaseSupersededSocket();
  setSendButtonState(false);
  refreshChainLength();
  if (PU.stopRequested) {
    createSystemMessage("Stopped.");
    PU.stopRequested = false;
  }
  if (payload && payload.model) setModelBindingLabel(PU.productShown, payload.model);
  speakReply(replyBlocks);
}

function handleError(payload) {
  const errMsg = payload.text || "Unknown error";
  const status = Number(payload && payload.status);
  const origin = status >= 500 ? "upstream failed" : status >= 400 ? "refused" : "this build failed";
  if (PU.currentAssistantEl) {
    discardAssistantRender();
    PU.currentAssistantEl.classList.remove("typing");
    PU.currentAssistantEl.className = "msg error";
    PU.currentAssistantEl.textContent = `${origin}: ${errMsg}`;
    PU.currentAssistantEl = null;
    PU.currentAssistantBlocks = [];
  } else {
    createSystemMessage(origin + ": " + errMsg);
  }
  PU.stopRequested = false;
  releaseSupersededSocket();
  setSendButtonState(false);
  refreshChainLength();
}

function handleNotice(payload) {
  const text = payload && payload.text ? payload.text : "";
  if (text) showNotice(text);
}

const FRAME_HANDLERS = {
  approval_ask: (payload) => showApprovalBar(payload.command),
  block_start: handleBlockStart,
  block_delta: handleBlockDelta,
  block_end: handleBlockEnd,
  tool_start: handleToolStart,
  tool_end: handleToolEnd,
  turn_snapshot: handleTurnSnapshot,
  done: handleDone,
  error: handleError,
  notice: handleNotice,
  usage: showUsage,
  busy: handleBusy,
};

function dispatchFrame(data) {
  const handler = FRAME_HANDLERS[data.type];
  if (handler) handler(data.payload);
}

function handleSocketClose(refused) {
  clearWatchdog();
  releaseSupersededSocket();
  discardPendingApproval();
  if (PU.isStreaming) {
    removeCurrentAssistantMessage();
    setSendButtonState(false);
    PU.replyLostToDisconnect = true;
  }
  refreshChainLength();
  if (refused) {
    PU.replyLostToDisconnect = false;
    setConnectionState("offline");
    if (PU.busyRefusals <= MAX_BUSY_RETRIES) scheduleReconnect();
    return;
  }
  PU.busyRefusals = 0;
  setConnectionState("offline");
  scheduleReconnect();
}

function resyncAfterReconnect() {
  refreshChainLength();
  if (PU.composer.messagesEl.childElementCount === 0) loadHistory().then(scrollToBottom);
}

function connectWebSocket() {
  clearTimeout(PU.reconnectTimer);
  PU.reconnectTimer = null;
  if (PU.ws &&
      (PU.ws.readyState === WebSocket.CONNECTING || PU.ws.readyState === WebSocket.OPEN)) {
    return;
  }

  const url = new URL(PU.self.origin);
  url.protocol = url.protocol === "https:" ? "wss:" : "ws:";
  url.pathname = "/ws";
  url.search = `?client=${encodeURIComponent(pageClientId())}`;
  const ws = new WebSocket(url.toString());
  PU.ws = ws;
  let refused = false;

  ws.onopen = () => {
    if (ws !== PU.ws) return;
    PU.reconnectAttempts = 0;
    setConnectionState("online");
    resyncAfterReconnect();
  };

  ws.onmessage = (event) => {
    if (ws !== PU.ws && ws !== PU.supersededSocket) return;
    let data;
    try {
      data = JSON.parse(event.data);
    } catch (_) {
      return;
    }
    if (data.type === "busy") {
      refused = true;
    } else {
      PU.busyRefusals = 0;
    }
    if (data.type === "block_start" || data.type === "block_delta" || data.type === "block_end" ||
        data.type === "tool_start" || data.type === "tool_end" || data.type === "turn_snapshot") {
      armWatchdog();
    }
    dispatchFrame(data);
  };

  ws.onclose = () => {
    if (ws !== PU.ws) return;
    PU.ws = null;
    handleSocketClose(refused);
  };
  ws.onerror = () => {};
}
