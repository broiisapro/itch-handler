#pragma once

#include <string_view>

namespace itch {

// The version of the library, for example "1.0.0". It comes from CMakeLists.txt.
std::string_view version() noexcept;

}  // namespace itch
