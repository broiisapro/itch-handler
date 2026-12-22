#include "itch/output/writer.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <span>
#include <string>
#include <system_error>

namespace itch::output {
namespace {

constexpr std::size_t kBufferBytes = std::size_t{1} << 20U;

std::string cannot(const char* what, const std::filesystem::path& path,
                   const std::error_code& why) {
  return std::string("cannot ") + what + " " + path.string() + ": " + why.message();
}

std::error_code last_error() { return {errno, std::generic_category()}; }

template <class Record>
void start(detail::BufferedFile& file, const std::filesystem::path& path, std::string& error) {
  if (!error.empty()) {
    return;
  }
  file.open(path, error);
  const FileHeader header{.kind = Record::kKind, .record_size = sizeof(Record)};
  file.append(std::as_bytes(std::span(&header, 1)), error);
}

}  // namespace

namespace detail {

BufferedFile::~BufferedFile() {
  if (file_ != nullptr) {
    std::string ignored;  // whoever wants to know calls close()
    close(ignored);
  }
}

void BufferedFile::fail(std::string& error) const {
  if (error.empty()) {
    error = cannot("write", path_, last_error());
  }
}

void BufferedFile::open(const std::filesystem::path& path, std::string& error) {
  path_ = path;
  file_ = std::fopen(path.c_str(), "wb");
  if (file_ == nullptr) {
    fail(error);
    return;
  }
  // Our own buffer is the only one, so a failed write is seen where it happens.
  static_cast<void>(std::setvbuf(file_, nullptr, _IONBF, 0));
  buffer_.reserve(kBufferBytes);
}

void BufferedFile::append(std::span<const std::byte> bytes, std::string& error) {
  if (file_ == nullptr) {
    return;
  }
  if (buffer_.size() + bytes.size() > kBufferBytes) {
    flush(error);
  }
  buffer_.insert(buffer_.end(), bytes.begin(), bytes.end());
}

void BufferedFile::flush(std::string& error) {
  if (std::fwrite(buffer_.data(), 1, buffer_.size(), file_) != buffer_.size()) {
    fail(error);
  }
  buffer_.clear();
}

void BufferedFile::close(std::string& error) {
  if (file_ == nullptr) {
    return;
  }
  flush(error);
  if (std::fclose(file_) != 0) {
    fail(error);
  }
  file_ = nullptr;
}

}  // namespace detail

OutputWriter::OutputWriter(const std::filesystem::path& directory) : directory_(directory) {
  std::error_code why;
  std::filesystem::create_directories(directory_, why);
  if (!why) {
    // A summary says that a run finished, so the one from an earlier run has to go first.
    std::filesystem::remove(directory_ / "summary.json", why);
  }
  if (why) {
    error_ = cannot("use", directory_, why);
    return;
  }
  start<TopOfBookRecord>(top_of_book_, directory_ / "tob.bin", error_);
  start<TradeRecord>(trades_, directory_ / "trades.bin", error_);
  start<SymbolRecord>(symbols_, directory_ / "symbols.bin", error_);
  start<ViolationRecord>(violations_, directory_ / "violations.bin", error_);
}

bool OutputWriter::finish(const Summary& summary) {
  top_of_book_.close(error_);
  trades_.close(error_);
  symbols_.close(error_);
  violations_.close(error_);
  if (!error_.empty()) {
    return false;
  }

  const std::filesystem::path path = directory_ / "summary.json";
  const std::string json = to_json(summary);
  detail::BufferedFile file;
  file.open(path, error_);
  file.append(std::as_bytes(std::span(json)), error_);
  file.close(error_);
  if (!error_.empty()) {
    std::error_code ignored;
    std::filesystem::remove(path, ignored);  // half a summary is worse than none
    return false;
  }
  return true;
}

}  // namespace itch::output
