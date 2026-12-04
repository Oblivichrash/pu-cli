// SPDX-License-Identifier: GPL-3.0-only
// What a message carries besides its words, drawn under them.
//
// The bytes are not here and never were: a block names a pager buffer, and `/api/attachment`
// is the one place that answers with the bytes. That is what keeps a picture out of the
// transcript JSON -- a four-megabyte reply would be fetched and re-parsed on every reload, and
// the store already knows how to evict what it can no longer afford to keep.

"use strict";

// A name and a size, for the kinds this page cannot show. The alternative is a broken image,
// which reads as a bug rather than as a file nobody can draw.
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
  // The one address a stored picture has. A source the store no longer holds answers 404 and
  // the browser draws its own placeholder, which is the honest outcome: the bytes were evicted.
  img.src = `/api/attachment?id=${encodeURIComponent(attachment.source || "")}`;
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

// Draws what one message carried, in the order it carried it. Called for a user turn whose
// message had attachments; a message with none draws nothing at all rather than an empty box.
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
