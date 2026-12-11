// SPDX-License-Identifier: GPL-3.0-only

"use strict";

const BLOCK_TYPES = {
  REASONING: "reasoning",
  TOOL: "tool",
  TEXT: "text",
};

const COLLAPSIBLE_KINDS = new Set([BLOCK_TYPES.REASONING, BLOCK_TYPES.TOOL]);
