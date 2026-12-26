// SPDX-License-Identifier: GPL-3.0-only

"use strict";

PU.announce = showNotice;

PU.composer.messagesEl = document.getElementById("messages");
PU.composer.inputEl = document.getElementById("input");
PU.composer.sendBtn = document.getElementById("send");
PU.composer.productSelect = document.getElementById("product-select");
PU.composer.protocolSelect = document.getElementById("protocol-select");
PU.composer.addressInput = document.getElementById("model-binding-address");
PU.composer.settingsRows = document.getElementById("settings-rows");
PU.composer.settingsReset = document.getElementById("settings-reset");

PU.composer.settingsReset.addEventListener("click", resetSettings);
const followProduct = () => {
  const product = PU.composer.productSelect ? PU.composer.productSelect.value : "";
  if (!product) return;
  PU.protocolShown = productDefaultProtocol(product);
  renderProtocolChoices(product, PU.protocolShown);
  followProtocol();
};
PU.composer.productSelect.addEventListener("change", followProduct);

const followProtocol = () => {
  const product = PU.composer.productSelect ? PU.composer.productSelect.value : "";
  const protocol = PU.composer.protocolSelect ? PU.composer.protocolSelect.value : "";
  PU.protocolShown = protocol;
  if (PU.composer.addressInput) PU.composer.addressInput.value = routeAddress(product, protocol);
  renderReasoningChoices();
  loadModelsFor(product, protocol);
};
if (PU.composer.protocolSelect) PU.composer.protocolSelect.addEventListener("change", followProtocol);
PU.composer.sendBtn.addEventListener("click", sendMessage);

const micBtn = document.getElementById("mic");
if (micBtn) {
  micBtn.addEventListener("mousedown", (e) => {
    e.preventDefault();
    startRecording();
  });
  micBtn.addEventListener("mouseup", (e) => {
    e.preventDefault();
    stopRecording();
  });
  micBtn.addEventListener("mouseleave", () => {
    if (PU.recording) stopRecording();
  });
  micBtn.addEventListener("touchstart", (e) => {
    e.preventDefault();
    startRecording();
  }, { passive: false });
  micBtn.addEventListener("touchend", (e) => {
    e.preventDefault();
    stopRecording();
  });
}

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
window.addEventListener("resize", resizeComposerInput);

installAttachInput();

connectWebSocket();

(async () => {
  await loadEndpoints();
  await loadSession();
})();
