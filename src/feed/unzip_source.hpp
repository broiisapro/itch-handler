#pragma once

#include <memory>

#include "itch/feed/source.hpp"

namespace itch::feed::detail {

// A source that gives the bytes of another one, unzipped with zlib or with zlib-ng when they are
// gzip data, and unchanged when they aren't.
std::unique_ptr<ByteSource> unzip_with_zlib(std::unique_ptr<ByteSource> input);
std::unique_ptr<ByteSource> unzip_with_zlib_ng(std::unique_ptr<ByteSource> input);

}  // namespace itch::feed::detail
