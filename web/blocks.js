// SPDX-License-Identifier: GPL-3.0-only

"use strict";

const BLOCK_TYPES = {
  GROUP: "group",
  REASONING: "reasoning",
  TOOL: "tool",
  TEXT: "text",
  THINKING: "reasoning",
  TOOL_CALL: "tool",
};

const COLLAPSIBLE_KINDS = new Set([BLOCK_TYPES.REASONING, BLOCK_TYPES.TOOL]);
