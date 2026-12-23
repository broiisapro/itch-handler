#include <zlib.h>

#include <memory>
#include <utility>

#include "unzip_source.hpp"
#include "unzip_source_impl.hpp"

namespace itch::feed::detail {

namespace {

static_assert(step_from(Z_OK) == Step::kProgress && step_from(Z_BUF_ERROR) == Step::kProgress &&
              step_from(Z_STREAM_END) == Step::kEndOfPart &&
              step_from(Z_MEM_ERROR) == Step::kNoMemory &&
              step_from(Z_DATA_ERROR) == Step::kBadData && kGzipOnly == MAX_WBITS + 16);

struct Zlib {
  using Stream = z_stream;
  static Step start(Stream& stream) { return step_from(inflateInit2(&stream, kGzipOnly)); }
  static Step step(Stream& stream) { return step_from(inflate(&stream, Z_NO_FLUSH)); }
  static void restart(Stream& stream) { inflateReset(&stream); }
  static void stop(Stream& stream) { inflateEnd(&stream); }
};

}  // namespace

std::unique_ptr<ByteSource> unzip_with_zlib(std::unique_ptr<ByteSource> input) {
  return std::make_unique<UnzipSource<Zlib>>(std::move(input));
}

}  // namespace itch::feed::detail
