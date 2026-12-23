#pragma once

#include <gtest/gtest.h>
#include <unistd.h>

#include <filesystem>
#include <string>

// A path in the shared temporary folder that no other run of these tests uses at the same time,
// such as the run of another build. `extension` starts with its dot, when there is one.
inline std::filesystem::path temporary(const std::string& name, const std::string& extension = "") {
  return std::filesystem::path(testing::TempDir()) /
         (name + "_" + std::to_string(::getpid()) + extension);
}
