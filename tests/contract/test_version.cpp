#include <gtest/gtest.h>

#include <fstream>
#include <sstream>
#include <string>

#include "itch/version.hpp"

namespace {

// The version is written down twice, in CMakeLists.txt and in vcpkg.json.
TEST(Version, LibraryAndPackageManifestAgree) {
  std::ifstream file(ITCH_MANIFEST);
  ASSERT_TRUE(file) << "can't open " << ITCH_MANIFEST;
  std::stringstream manifest;
  manifest << file.rdbuf();

  const std::string expected = "\"version\": \"" + std::string(itch::version()) + "-broken\"";
  EXPECT_NE(manifest.str().find(expected), std::string::npos) << "vcpkg.json lacks " << expected;
}

}  // namespace
