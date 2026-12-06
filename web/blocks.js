// SPDX-License-Identifier: GPL-3.0-only

"use strict";

const BLOCK_TYPES = {
  THINKING: "thinking",
  TOOL_CALL: "tool_call",
  SUBTASK: "subtask",
  TEXT: "text",
};

const SUBTASK_TOOLS = new Set(["ask_dir"]);

function blockKindForTool(name) {
  return SUBTASK_TOOLS.has(name) ? BLOCK_TYPES.SUBTASK : BLOCK_TYPES.TOOL_CALL;
}
