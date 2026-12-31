// SPDX-License-Identifier: GPL-3.0-only
#pragma once

// The configuration error vocabulary lives in `core/error.hpp`: llm, products,
// config and runtime all raise it, so it cannot belong to any one of them.
// This header stays as the include path callers already write.
#include "core/error.hpp"
