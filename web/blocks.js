// SPDX-License-Identifier: GPL-3.0-only

"use strict";

const BLOCK_TYPES = {
  GROUP: "group",
  ACTIVITY: "activity",
  REASONING: "reasoning",
  TOOL: "tool",
  TEXT: "text",
  THINKING: "reasoning",
  TOOL_CALL: "tool",
};

const ACTIVITY_KINDS = new Set([BLOCK_TYPES.REASONING, BLOCK_TYPES.TOOL]);
const COLLAPSIBLE_KINDS = new Set([BLOCK_TYPES.ACTIVITY, BLOCK_TYPES.REASONING, BLOCK_TYPES.TOOL]);
