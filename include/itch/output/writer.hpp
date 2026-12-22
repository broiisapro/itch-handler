#pragma once

#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

#include "itch/output/summary.hpp"
#include "itch/records.hpp"

namespace itch::output {

namespace detail {

// One file, written through a buffer of its own. The first failure is remembered and everything
// after it is ignored.
class BufferedFile {
 public:
  BufferedFile() = default;
  BufferedFile(const BufferedFile&) = delete;
  BufferedFile& operator=(const BufferedFile&) = delete;
  ~BufferedFile();

  void open(const std::filesystem::path& path, std::string& error);
  void append(std::span<const std::byte> bytes, std::string& error);
  // Writes what is left and closes the file. Some errors only show up here.
  void close(std::string& error);

 private:
  void flush(std::string& error);
  void fail(std::string& error) const;

  std::filesystem::path path_;
  std::FILE* file_ = nullptr;
  std::vector<std::byte> buffer_;
};

}  // namespace detail

// Writes the output folder of a replay: tob.bin, trades.bin, symbols.bin, violations.bin and,
// last of all, summary.json. The folder is made when it isn't there, and files from an earlier
// run are replaced.
//
// Nothing throws when a file can't be written. error() then says what happened, later writes do
// nothing, and finish() returns false. So a run may check once, at the end.
class OutputWriter {
 public:
  explicit OutputWriter(const std::filesystem::path& directory);
  OutputWriter(const OutputWriter&) = delete;
  OutputWriter& operator=(const OutputWriter&) = delete;
  ~OutputWriter() = default;  // without finish() there is no summary.json

  void write(const TopOfBookRecord& record) { append(top_of_book_, record); }
  void write(const TradeRecord& record) { append(trades_, record); }
  void write(const SymbolRecord& record) { append(symbols_, record); }
  void write(const ViolationRecord& record) { append(violations_, record); }

  // Closes the files and, when all of them are whole, writes summary.json.
  [[nodiscard]] bool finish(const Summary& summary);

  // Empty while all is well.
  [[nodiscard]] const std::string& error() const { return error_; }

 private:
  template <class Record>
  void append(detail::BufferedFile& file, const Record& record) {
    if (error_.empty()) {
      file.append(std::as_bytes(std::span(&record, 1)), error_);
    }
  }

  std::filesystem::path directory_;
  std::string error_;
  detail::BufferedFile top_of_book_;
  detail::BufferedFile trades_;
  detail::BufferedFile symbols_;
  detail::BufferedFile violations_;
};

}  // namespace itch::output
