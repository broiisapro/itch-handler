#pragma once

#include <cstdint>

// How often this test program has asked for memory with `new` until now.
std::uint64_t allocation_count();
