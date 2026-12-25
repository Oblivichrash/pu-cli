// SPDX-License-Identifier: GPL-3.0-only
#include "products/catalogue_cache.hpp"

namespace pu::products {

void ResetCatalogueCache() { CatalogueCache::Instance().Clear(); }

}  // namespace pu::products
