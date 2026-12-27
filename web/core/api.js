// SPDX-License-Identifier: GPL-3.0-only

"use strict";

class ApiError extends Error {
  constructor(status, body) {
    super((body && body.error) || `HTTP ${status}`);
    this.name = "ApiError";
    this.status = status;
    this.body = body;
  }
}

async function apiJson(path, init) {
  const res = await fetch(PU.self.origin + path, init);
  let body = null;
  try {
    body = await res.json();
  } catch (_) {
  }
  if (!res.ok) throw new ApiError(res.status, body);
  return body;
}

function fetchJson(path) {
  return apiJson(path);
}

function postJson(path, body) {
  return apiJson(path, {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify(body),
  });
}

async function postAudio(path, blob) {
  const res = await fetch(PU.self.origin + path, {
    method: "POST",
    headers: blob.type ? { "Content-Type": blob.type } : {},
    body: blob,
  });
  let body = null;
  try {
    body = await res.json();
  } catch (_) {}
  if (!res.ok) throw new ApiError(res.status, body);
  return body;
}
