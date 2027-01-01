// SPDX-License-Identifier: GPL-3.0-only

"use strict";

function renderBlocks(blocks, container) {
  container.replaceChildren();
  for (const block of blocks) {
    const el = createBlockNode(block);
    if (el) container.appendChild(el);
  }
}

// A turn's price comes back as one subtotal per unit the product billed in; a turn that
// reported none renders no price rather than a placeholder.
function costText(cost) {
  if (!cost || typeof cost !== "object" || Array.isArray(cost)) return null;
  const parts = [];
  for (const [unit, amount] of Object.entries(cost)) {
    if (!Number.isFinite(Number(amount))) continue;
    parts.push(`${Number(amount)} ${unit}`.trim());
  }
  return parts.length ? parts.join(", ") : null;
}

function usageDetailRows(usage) {
  const rows = [];
  const count = (value) => (Number.isFinite(Number(value)) ? Number(value).toLocaleString() : null);
  const sent = count(usage.request_tokens);
  const prompt = count(usage.prompt_tokens);
  if (sent !== null) rows.push(["Sent", `${sent} tok`]);
  if (prompt !== null && prompt !== sent) rows.push(["Billed prompt", `${prompt} tok`]);
  const completion = count(usage.completion_tokens);
  if (completion !== null) rows.push(["Completion", `+${completion} tok`]);
  const total = count(usage.total_tokens);
  if (total !== null) rows.push(["Total", `${total} tok`]);
  const cached = count(usage.cached_tokens);
  if (cached !== null && cached !== "0") rows.push(["Cached", `${cached} tok`]);
  const reasoning = count(usage.reasoning_tokens);
  if (reasoning !== null && reasoning > 0) rows.push(["Reasoning", `${reasoning} tok`]);
  if (Number.isFinite(Number(usage.rounds)) && Number(usage.rounds) > 1) {
    rows.push(["Calls", String(Number(usage.rounds))]);
  }
  const duration = count(usage.duration_ms);
  if (duration !== null && duration > 0) rows.push(["Duration", `${duration} ms`]);
  const cost = costText(usage.cost);
  if (cost) rows.push(["Cost", cost]);
  return rows;
}

// The foot keeps the two numbers a reader acts on: what the last request sent
// against the window and what the turn cost. Every other accounting figure —
// the billed prompt sum, the completion and cache split, timing — lives in the
// hover detail, so the line stays one fact wide.
function usageLineNode(usage) {
  const holder = document.createElement("span");
  holder.className = "msg-usage";

  const sent = Number(usage.request_tokens);
  const billed = Number(usage.prompt_tokens);
  const core = Number.isFinite(sent) ? sent
      : (Number.isFinite(billed) ? billed : null);
  const cost = costText(usage.cost);
  if (core === null && !cost) {
    holder.hidden = true;
    return holder;
  }
  const parts = [];
  if (core !== null) parts.push(`${core.toLocaleString()} tok`);
  if (cost) parts.push(cost);
  const line = document.createElement("span");
  line.textContent = parts.join("  ·  ");
  holder.appendChild(line);

  const rows = usageDetailRows(usage);
  if (rows.length > 1 || (rows.length === 1 && rows[0][0] !== "Sent")) {
    const tip = document.createElement("span");
    tip.className = "tip";
    tip.setAttribute("role", "tooltip");
    const dl = document.createElement("dl");
    dl.className = "tip-rows";
    for (const [term, value] of rows) {
      const row = document.createElement("div");
      row.className = "agent-hover-row";
      const dt = document.createElement("dt");
      dt.textContent = term;
      const dd = document.createElement("dd");
      dd.textContent = value;
      row.append(dt, dd);
      dl.appendChild(row);
    }
    tip.appendChild(dl);
    holder.appendChild(tip);
  }
  return holder;
}

function timeLineNode(timestamp) {
  const time = document.createElement("time");
  time.className = "msg-time";
  time.dateTime = timestamp;
  const when = new Date(timestamp);
  if (Number.isNaN(when.getTime())) {
    time.textContent = timestamp;
    return time;
  }
  const clock = (date) => date.toLocaleTimeString(undefined, {
    hour: "2-digit", minute: "2-digit", second: "2-digit", hour12: false
  });
  const full = `${when.toLocaleDateString()} ${clock(when)}`;
  time.textContent = when.toDateString() === new Date().toDateString() ? clock(when) : full;
  time.title = full;
  return time;
}

function metadataLineNode(usage, timestamp) {
  const line = document.createElement("span");
  line.className = "msg-meta";
  if (timestamp) line.appendChild(timeLineNode(timestamp));
  if (usage) line.appendChild(usageLineNode(usage));
  return line;
}

function messageText(blocks) {
  const parts = [];
  for (const block of blocks || []) {
    if (block.kind !== BLOCK_TYPES.TEXT) continue;
    const text = String(block.text || "").trim();
    if (text) parts.push(text);
  }
  return parts.join("\n\n");
}

function copyMessage(text) {
  if (!text) return true;
  if (navigator.clipboard && navigator.clipboard.writeText) {
    navigator.clipboard.writeText(text).catch(() => copyFallback(text));
    return true;
  }
  if (!copyFallback(text)) {
    showNotice("Could not copy: the clipboard is not reachable from this page.");
    return false;
  }
  return true;
}

function copyFallback(text) {
  const field = document.createElement("textarea");
  field.value = text;
  field.setAttribute("readonly", "");
  field.style.position = "fixed";
  field.style.opacity = "0";
  document.body.appendChild(field);
  field.select();
  let ok = false;
  try {
    ok = document.execCommand("copy");
  } catch (e) {
    ok = false;
  }
  field.remove();
  return ok;
}

// A user message carries its own foot, under the bubble: copy the text, or step the
// conversation back to before this turn so the next message replaces it.
function userFootNode(el, turn) {
  const foot = document.createElement("div");
  foot.className = "msg-foot user-foot";
  const copy = document.createElement("button");
  copy.type = "button";
  copy.className = "msg-copy";
  copy.setAttribute("aria-label", "Copy this message");
  copy.title = "Copy";
  copy.innerHTML = COPY_ICON_SVG;
  copy.addEventListener("click", (event) => {
    event.stopPropagation();
    const text = messageText(blocksOf(el));
    if (!text) {
      showNotice("There is no text in this message to copy.");
      return;
    }
    copyMessage(text);
  });
  foot.appendChild(copy);
  if (turn > 0) {
    const rewind = document.createElement("button");
    rewind.type = "button";
    rewind.className = "msg-copy";
    rewind.setAttribute("aria-label", "Step back to before this message");
    rewind.title = "Rewind";
    rewind.innerHTML = REWIND_ICON_SVG;
    rewind.addEventListener("click", async (event) => {
      event.stopPropagation();
      if (PU.isStreaming) {
        showNotice("Cannot step back while a reply is streaming.");
        return;
      }
      try {
        await postJson("/api/rewind", { turn });
      } catch (e) {
        showNotice("Could not step back: " + e.message);
        return;
      }
      for (let node = el; node; node = node.nextElementSibling) node.remove();
      if (PU.currentAssistantEl && !PU.composer.messagesEl.contains(PU.currentAssistantEl)) {
        PU.currentAssistantEl = null;
        PU.currentAssistantBlocks = [];
      }
      PU.chainLength = turn - 1;
    });
    foot.appendChild(rewind);
  }
  return foot;
}

const COPY_ICON_SVG = '<svg class="icon" viewBox="0 0 24 24" aria-hidden="true" focusable="false">'
    + '<rect x="9" y="9" width="13" height="13" rx="2"/>'
    + '<path d="M5 15H4a2 2 0 0 1-2-2V4a2 2 0 0 1 2-2h9a2 2 0 0 1 2 2v1"/></svg>';

const REWIND_ICON_SVG = '<svg class="icon" viewBox="0 0 24 24" aria-hidden="true" focusable="false">'
    + '<path d="M9 14 4 9l5-5"/>'
    + '<path d="M4 9h10.5a5.5 5.5 0 0 1 5.5 5.5a5.5 5.5 0 0 1-5.5 5.5H11"/></svg>';

function assistantFootNode(el, usage, timestamp) {
  const foot = document.createElement("div");
  foot.className = "msg-foot";
  const copy = document.createElement("button");
  copy.type = "button";
  copy.className = "msg-copy";
  copy.setAttribute("aria-label", "Copy this message");
  copy.title = "Copy";
  copy.innerHTML = COPY_ICON_SVG;
  copy.addEventListener("click", (event) => {
    event.stopPropagation();
    const text = messageText(blocksOf(el));
    if (!text) {
      showNotice("There is no text in this message to copy.");
      return;
    }
    copyMessage(text);
  });
  foot.appendChild(copy);
  if (usage || timestamp) foot.appendChild(metadataLineNode(usage, timestamp));
  return foot;
}

const USER_AVATAR_SVG = '<svg class="icon" viewBox="0 0 24 24" aria-hidden="true" focusable="false">'
    + '<circle cx="12" cy="8" r="4"/>'
    + '<path d="M4 21a8 8 0 0 1 16 0"/></svg>';

const ASSISTANT_AVATAR_SVG = '<svg class="icon" viewBox="0 0 24 24" aria-hidden="true" focusable="false">'
    + '<path d="M12 3v3"/>'
    + '<path d="M12 18v3"/>'
    + '<path d="M3 12h3"/>'
    + '<path d="M18 12h3"/>'
    + '<path d="m5.6 5.6 2.1 2.1"/>'
    + '<path d="m16.3 16.3 2.1 2.1"/>'
    + '<path d="m18.4 5.6-2.1 2.1"/>'
    + '<path d="m7.7 16.3-2.1 2.1"/>'
    + '<circle cx="12" cy="12" r="4"/></svg>';

function avatarNode(role) {
  const avatar = document.createElement("span");
  avatar.className = "msg-avatar";
  if (role !== "assistant") avatar.setAttribute("aria-hidden", "true");
  avatar.innerHTML = role === "assistant" ? ASSISTANT_AVATAR_SVG : USER_AVATAR_SVG;
  return avatar;
}

function createMessage(role, blocks, turn, text, usage, attachments, timestamp) {
  const el = document.createElement("div");
  el.className = "msg " + role;
  el._puBlocks = blocks || [];

  const bubble = document.createElement("div");
  bubble.className = "msg-bubble";
  if (role === "assistant") el.appendChild(avatarNode(role));
  el.appendChild(bubble);
  if (role !== "assistant") el.appendChild(avatarNode(role));

  const container = document.createElement("div");
  container.className = "blocks-container";
  bubble.appendChild(container);

  if (blocks) renderBlocks(blocks, container);
  renderAttachments(attachments, container);

  if (role === "assistant") {
    const avatar = el.querySelector(":scope > .msg-avatar");
    const label = [PU.modelBindingModelShown, PU.productShown].filter(Boolean).join(" · ") || "Assistant";
    avatar.title = label;
    avatar.setAttribute("aria-label", label);
    if (usage || timestamp) bubble.appendChild(assistantFootNode(el, usage, timestamp));
  }

  if (role === "user" && typeof turn === "number" && turn > 0) {
    el.dataset.turn = String(turn);
    el.dataset.text = text || "";
  }

  if (role === "user") el.appendChild(userFootNode(el, typeof turn === "number" ? turn : 0));

  const wasAtBottom = isAtBottom();
  PU.composer.messagesEl.appendChild(el);
  if (wasAtBottom) scrollToBottom();
  return el;
}

function blocksOf(el) {
  const stored = el._puBlocks;
  if (Array.isArray(stored)) return stored;
  const text = el.dataset.text || "";
  return text ? [{ id: "copied-text", kind: BLOCK_TYPES.TEXT, text, children: [] }] : [];
}
