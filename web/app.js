// SPDX-License-Identifier: GPL-3.0-only

"use strict";

PU.announce = showNotice;

PU.composer.messagesEl = document.getElementById("messages");
PU.composer.inputEl = document.getElementById("input");
PU.composer.sendBtn = document.getElementById("send");
PU.composer.vendorSelect = document.getElementById("vendor-select");
PU.composer.protocolSelect = document.getElementById("protocol-select");
PU.composer.addressInput = document.getElementById("endpoint-address");
PU.composer.settingsRows = document.getElementById("settings-rows");
PU.composer.settingsReset = document.getElementById("settings-reset");

PU.composer.settingsReset.addEventListener("click", resetSettings);
const followVendor = () => {
  const vendor = PU.composer.vendorSelect ? PU.composer.vendorSelect.value : "";
  if (!vendor) return;
  PU.protocolShown = vendorDefaultProtocol(vendor);
  renderProtocolChoices(vendor, PU.protocolShown);
  followProtocol();
};
PU.composer.vendorSelect.addEventListener("change", followVendor);

const followProtocol = () => {
  const vendor = PU.composer.vendorSelect ? PU.composer.vendorSelect.value : "";
  const protocol = PU.composer.protocolSelect ? PU.composer.protocolSelect.value : "";
  PU.protocolShown = protocol;
  if (PU.composer.addressInput) PU.composer.addressInput.value = routeAddress(vendor, protocol);
  loadModelsFor(vendor, protocol);
};
if (PU.composer.protocolSelect) PU.composer.protocolSelect.addEventListener("change", followProtocol);
PU.composer.sendBtn.addEventListener("click", sendMessage);

PU.composer.inputEl.addEventListener("compositionstart", () => { PU.composer.composing = true; });
PU.composer.inputEl.addEventListener("compositionend", () => { PU.composer.composing = false; });
PU.composer.inputEl.addEventListener("keydown", (e) => {
  if (e.key === "Enter" && !e.shiftKey && !PU.composer.composing && !PU.isStreaming) {
    e.preventDefault();
    sendMessage();
  } else if (e.key === "Escape" && PU.editing) {
    e.preventDefault();
    cancelEdit(true);
  }
});
PU.composer.inputEl.addEventListener("input", resizeComposerInput);

installAttachInput();
installVoiceInput();
installVoiceOutput();
installRealtime();

connectWebSocket();

(async () => {
  await loadEndpoints();
  await loadSession();
})();
