// SPDX-License-Identifier: GPL-3.0-only
#define CATCH_CONFIG_RUNNER
#include <catch2/catch_session.hpp>
#include <catch2/catch_test_case_info.hpp>
#include <catch2/interfaces/catch_interfaces_reporter.hpp>
#include <catch2/reporters/catch_reporter_event_listener.hpp>
#include <catch2/reporters/catch_reporter_registrars.hpp>

#include "llm/catalogue_cache.hpp"

namespace {

// Every case starts with an empty catalogue cache: a case about the wire is not
// also a case about what an earlier case cached.
class CatalogueCacheResetter final : public Catch::EventListenerBase {
 public:
  using Catch::EventListenerBase::EventListenerBase;

  void testCaseStarting(const Catch::TestCaseInfo&) override { pu::llm::ResetCatalogueCache(); }
};

}  // namespace

CATCH_REGISTER_LISTENER(CatalogueCacheResetter)

int main(int argc, char* argv[]) {
  pu::llm::ResetCatalogueCache();
  const int result = Catch::Session().run(argc, argv);
  pu::llm::ResetCatalogueCache();
  return result;
}
