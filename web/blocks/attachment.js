// SPDX-License-Identifier: GPL-3.0-only

"use strict";

function fileChip(attachment) {
  const chip = document.createElement("div");
  chip.className = "attachment attachment-file";

  const label = document.createElement("span");
  label.className = "attachment-name";
  label.textContent = attachment.name || attachment.media_type || "file";
  chip.appendChild(label);

  if (attachment.media_type) {
    const type = document.createElement("span");
    type.className = "attachment-type";
    type.textContent = attachment.media_type;
    chip.appendChild(type);
  }
  return chip;
}

function picture(attachment) {
  const figure = document.createElement("figure");
  figure.className = "attachment attachment-image";

  const img = document.createElement("img");
  img.src = PU.self.origin + `/api/attachment?id=${encodeURIComponent(attachment.source || "")}`;
  img.alt = attachment.name || "attached picture";
  img.loading = "lazy";
  figure.appendChild(img);

  if (attachment.name) {
    const caption = document.createElement("figcaption");
    caption.textContent = attachment.name;
    figure.appendChild(caption);
  }
  return figure;
}

function renderAttachments(attachments, container) {
  if (!Array.isArray(attachments) || attachments.length === 0) return;
  const row = document.createElement("div");
  row.className = "attachments";
  for (const attachment of attachments) {
    if (!attachment || typeof attachment !== "object") continue;
    row.appendChild(attachment.kind === "image" ? picture(attachment) : fileChip(attachment));
  }
  if (row.childElementCount > 0) container.appendChild(row);
}
