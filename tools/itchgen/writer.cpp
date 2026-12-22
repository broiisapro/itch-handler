#include "itchgen/writer.hpp"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <exception>
#include <stdexcept>
#include <string>

namespace itchgen {
namespace {

constexpr std::size_t kBlock = 64 * 1024;
constexpr int kGzipWindow = 15 + 16;  // the largest window, and 16 for a gzip wrapper
constexpr int kUnknownSystem = 255;

}  // namespace

struct StreamWriter::State {
  std::string path;
  std::FILE* file = nullptr;
  bool gzip = false;
  z_stream zip{};
  gz_header header{};
  Bytes pending;  // messages not yet written out
  std::array<Bytef, kBlock> packed{};

  ~State() {
    if (gzip) {
      deflateEnd(&zip);
    }
    if (file != nullptr) {
      std::fclose(file);
    }
  }

  [[noreturn]] void fail(const std::string& what) const {
    throw std::runtime_error(what + " " + path + ": " + std::strerror(errno));
  }

  void put(const void* data, std::size_t size) {
    if (size != 0 && std::fwrite(data, 1, size, file) != size) {
      fail("can't write");
    }
  }

  // Writes out what is pending. `last` also ends the gzip data.
  void flush(bool last) {
    if (!gzip) {
      put(pending.data(), pending.size());
      pending.clear();
      return;
    }
    zip.next_in = reinterpret_cast<Bytef*>(pending.data());
    zip.avail_in = static_cast<uInt>(pending.size());
    int result = Z_OK;
    do {
      zip.next_out = packed.data();
      zip.avail_out = static_cast<uInt>(packed.size());
      result = deflate(&zip, last ? Z_FINISH : Z_NO_FLUSH);
      put(packed.data(), packed.size() - zip.avail_out);
    } while (zip.avail_out == 0 || (last && result == Z_OK));
    pending.clear();
  }

  // Adds bytes to what is pending, a block at a time, so zlib never gets more than it can count.
  void add(std::span<const std::byte> bytes) {
    while (!bytes.empty()) {
      const std::size_t size = std::min(bytes.size(), kBlock);
      pending.insert(pending.end(), bytes.begin(), bytes.begin() + static_cast<long>(size));
      bytes = bytes.subspan(size);
      if (pending.size() >= kBlock) {
        flush(false);
      }
    }
  }
};

StreamWriter::StreamWriter(const std::filesystem::path& path, Compression compression)
    : state_(std::make_unique<State>()) {
  state_->path = path.string();
  state_->file = std::fopen(state_->path.c_str(), "wb");
  if (state_->file == nullptr) {
    state_->fail("can't open");
  }
  if (compression == Compression::kGzip) {
    if (deflateInit2(&state_->zip, Z_DEFAULT_COMPRESSION, Z_DEFLATED, kGzipWindow, 8,
                     Z_DEFAULT_STRATEGY) != Z_OK) {
      throw std::runtime_error("zlib didn't start");
    }
    state_->gzip = true;
    // Time 0 and no name already. The system is set too, or it would differ between machines.
    state_->header.os = kUnknownSystem;
    deflateSetHeader(&state_->zip, &state_->header);
  }
}

StreamWriter::~StreamWriter() {
  try {
    close();
  } catch (const std::exception&) {  // a destructor can't throw
  }
}

void StreamWriter::write_message(std::span<const std::byte> message) {
  Bytes framed;
  append_bytes(framed, message);
  write_raw(framed);
}

void StreamWriter::write_raw(std::span<const std::byte> bytes) {
  if (!state_) {
    throw std::runtime_error("the stream is already closed");
  }
  state_->add(bytes);
}

void StreamWriter::close() {
  if (!state_) {
    return;
  }
  // Closed from here on, even when something below fails.
  const std::unique_ptr<State> state = std::move(state_);
  state->flush(true);
  std::FILE* file = state->file;
  state->file = nullptr;
  if (std::fclose(file) != 0) {
    state->fail("can't close");
  }
}

}  // namespace itchgen
