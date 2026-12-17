// SPDX-License-Identifier: GPL-3.0-only
#include "llm/catalogue_cache.hpp"

namespace pu::llm {

void ResetCatalogueCache() { CatalogueCache::Instance().Clear(); }

}  // namespace pu::llm
