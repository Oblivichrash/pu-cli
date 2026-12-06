// SPDX-License-Identifier: GPL-3.0-only

"use strict";

const SERVERS_POLL_MS = 5000;

function serverLabel(server) {
  return server.name || `:${server.port}`;
}

function renderServers() {
  const toggle = document.getElementById("server-toggle");
  const list = document.getElementById("server-list");
  const name = document.getElementById("server-current");
  if (!toggle || !list || !name) return;

  name.textContent = PU.self.name || PU.self.origin;
  name.title = PU.self.name ? `${PU.self.name} — ${PU.self.origin}` : PU.self.origin;
  name.disabled = PU.others.length < 1;

  const unavailable = PU.othersRestricted === "loopback"
    ? "A machine's server list is read on the machine itself. This page reached one over the network."
    : (PU.othersRestricted === "unreachable" ? "The server list could not be read." : "");

  list.replaceChildren();
  toggle.hidden = false;
  toggle.disabled = PU.others.length < 1;
  toggle.title = unavailable || (PU.others.length < 1
    ? "No other server is running on this machine"
    : "Other servers on this machine");
  if (PU.others.length < 1) list.hidden = true;

  PU.others.forEach((server) => {
    const item = document.createElement("li");
    item.className = "server-row";
    item.title = `${serverLabel(server)} — ${siblingOrigin(server.port)}`;

    const label = document.createElement("button");
    label.type = "button";
    label.className = "server-name";
    label.textContent = serverLabel(server);
    label.addEventListener("click", () => {
      list.hidden = true;
      switchToServer(server);
    });
    item.appendChild(label);

    list.appendChild(item);
  });
}

async function refreshServers() {
  let servers = [];
  let restricted = null;
  try {
    const data = await fetchJson("/api/servers");
    servers = Array.isArray(data.servers) ? data.servers : [];
  } catch (error) {
    restricted = error && error.status === 403 ? "loopback" : "unreachable";
  }
  setOthers({ servers, restricted });
  renderServers();
}

async function adoptServer(server) {
  setSelf({ origin: siblingOrigin(server.port), name: serverLabel(server) });
  if (PU.ws) {
    PU.ws.onmessage = null;
    PU.ws.onclose = null;
    PU.ws.close();
    PU.ws = null;
  }
  releaseSupersededSocket();
  discardAssistantRender();
  PU.composer.messagesEl.replaceChildren();
  PU.isStreaming = false;
  setSendButtonState(false);
  renderServers();
  await loadEndpoints();
  await loadSession();
  await loadHistory();
  scrollToBottom();
  connectWebSocket();
}

async function switchToServer(server) {
  if (PU.isStreaming) {
    PU.announce("This server is still answering. Let the turn finish before switching.");
    return;
  }
  await adoptServer(server);
}

function startServerPolling() {
  const toggle = document.getElementById("server-toggle");
  const list = document.getElementById("server-list");
  if (toggle && list) {
    toggle.addEventListener("click", () => {
      list.hidden = !list.hidden;
    });
  }
  renderServers();
  refreshServers();
  setInterval(refreshServers, SERVERS_POLL_MS);
}
