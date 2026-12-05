#include "backlinedsp/core/Version.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("backlinedsp-core exposes a non-empty version string", "[core][version]")
{
    REQUIRE_FALSE(backlinedsp::core::versionString().empty());
}
