// SPDX-License-Identifier: GPL-3.0-only
#define CATCH_CONFIG_RUNNER
#include <catch2/catch_session.hpp>

#include "pu/model/vendor.hpp"

int main(int argc, char* argv[]) {
  pu::model::InstallVendorTable();
  return Catch::Session().run(argc, argv);
}
