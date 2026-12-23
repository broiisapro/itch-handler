#include <fcntl.h>
#include <gtest/gtest.h>
#include <sys/resource.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "gzip.hpp"
#include "itch/feed/reader.hpp"
#include "wire.hpp"

namespace {

using itch::feed::ByteSource;
using itch::feed::MemorySource;
using itch::feed::Reader;
using itch::feed::StreamEnd;
using itch::feed::StreamReport;
using Bytes = std::vector<std::byte>;

// Gives out a few bytes at a time, as a slow pipe would.
class DripSource final : public ByteSource {
 public:
  DripSource(std::span<const std::byte> bytes, std::size_t at_once)
      : rest_(bytes), at_once_(at_once) {}

 private:
  std::size_t do_read(std::span<std::byte> out) override {
    const std::size_t size = std::min({out.size(), rest_.size(), at_once_});
    std::copy_n(rest_.begin(), size, out.begin());
    rest_ = rest_.subspan(size);
    return size;
  }
  std::span<const std::byte> rest_;
  std::size_t at_once_;
};

// Breaks after its bytes, as a disk that fails would.
class BrokenSource final : public ByteSource {
 public:
  explicit BrokenSource(std::span<const std::byte> bytes) : bytes_(bytes) {}
  StreamEnd end() const noexcept override { return StreamEnd::kReadError; }
  std::error_code error() const noexcept override { return {EIO, std::generic_category()}; }

 private:
  std::size_t do_read(std::span<std::byte> out) override { return bytes_.read(out); }
  MemorySource bytes_;
};

struct Mode {
  std::string name;
  itch::feed::ReaderOptions options;
};

// Every test here runs in each of these modes. "pipeline" means a second thread for unzipping.
class ReaderTest : public testing::TestWithParam<Mode> {
 protected:
  void SetUp() override { options = GetParam().options; }

 public:
  static inline itch::feed::ReaderOptions options;  // for the readers that the current test makes
};
using itch::feed::Inflate;
INSTANTIATE_TEST_SUITE_P(Reader, ReaderTest,
                         testing::Values(Mode{"one_thread", {}}, Mode{"pipeline", {.threads = 2}},
                                         Mode{"zlib_ng", {.inflate = Inflate::kZlibNg}},
                                         Mode{"zlib_ng_pipeline",
                                              {.threads = 2, .inflate = Inflate::kZlibNg}}),
                         [](const auto& test) { return test.param.name; });

struct Result {
  std::vector<Bytes> messages;
  StreamReport report;
  std::uint64_t input_bytes = 0;
};

Result read_all(Reader& reader) {
  Result result;
  for (auto body = reader.next(); !body.empty(); body = reader.next()) {
    result.messages.emplace_back(body.begin(), body.end());
  }
  EXPECT_TRUE(reader.next().empty()) << "a message after the end";
  result.report = reader.report();
  result.input_bytes = reader.input_bytes();
  EXPECT_EQ(result.report.messages, result.messages.size());
  std::uint64_t bytes = 0;
  for (const Bytes& message : result.messages) bytes += message.size() + 2;
  EXPECT_EQ(result.report.bytes, bytes);
  return result;
}

Result read_all(std::unique_ptr<ByteSource> source, std::size_t block_size = 1 << 17) {
  itch::feed::ReaderOptions options = ReaderTest::options;
  options.block_size = block_size;
  Reader reader(std::move(source), options);
  return read_all(reader);
}

Result read_all(std::span<const std::byte> bytes, std::size_t block_size = 1 << 17) {
  return read_all(std::make_unique<MemorySource>(bytes), block_size);
}

Bytes operator+(Bytes a, const Bytes& b) {
  a.insert(a.end(), b.begin(), b.end());
  return a;
}

Bytes first(const Bytes& bytes, std::size_t size) {
  return {bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(size)};
}

// Messages of many lengths. The reader doesn't look inside them, so only their first byte is a
// message type. The numbers in them are spread out so that they don't compress well.
std::vector<Bytes> some_messages(std::size_t count) {
  constexpr std::size_t kLengths[] = {12, 39, 1, 36, 19, 50, 31, 2, 44, 255, 256, 23};
  std::vector<Bytes> messages;
  std::uint32_t state = 12345;
  for (std::size_t i = 0; i < count; ++i) {
    Bytes message(kLengths[i % std::size(kLengths)]);
    for (std::byte& b : message) {
      state = state * 1664525U + 1013904223U;
      b = static_cast<std::byte>(state >> 24);
    }
    message[0] = std::byte{'A'};
    messages.push_back(message);
  }
  return messages;
}

Bytes stream_of(const std::vector<Bytes>& messages) {
  Bytes stream;
  for (const Bytes& message : messages) append_message(stream, message);
  return stream;
}

// What was read must be the first messages, whole and unchanged.
void expect_first_messages(const Result& result, const std::vector<Bytes>& all) {
  ASSERT_LE(result.messages.size(), all.size());
  EXPECT_TRUE(std::equal(result.messages.begin(), result.messages.end(), all.begin()));
}

class TemporaryFile {
 public:
  explicit TemporaryFile(const Bytes& content) {
    const auto* test = testing::UnitTest::GetInstance()->current_test_info();
    std::string name = test->name();
    std::ranges::replace(name, '/', '_');  // there is one before the name of the parameter
    path_ = std::filesystem::temp_directory_path() /
            ("itch_feed_" + name + "_" + std::to_string(::getpid()));
    std::ofstream file(path_, std::ios::binary);
    file.write(reinterpret_cast<const char*>(content.data()),
               static_cast<std::streamsize>(content.size()));
  }
  TemporaryFile(const TemporaryFile&) = delete;
  TemporaryFile& operator=(const TemporaryFile&) = delete;
  ~TemporaryFile() {
    std::error_code ignored;
    std::filesystem::remove(path_, ignored);
  }
  std::string path() const { return path_.string(); }

 private:
  std::filesystem::path path_;
};

TEST_P(ReaderTest, PlainAndGzipGiveTheSameMessages) {
  const auto messages = some_messages(500);
  const Bytes plain = stream_of(messages);
  const Bytes zipped = gzip(plain);
  for (const Bytes& input : {plain, zipped}) {
    const Result result = read_all(input);
    EXPECT_EQ(result.messages, messages);
    EXPECT_EQ(result.report.end, StreamEnd::kComplete);
    EXPECT_EQ(result.report.bytes, plain.size());
    EXPECT_EQ(result.report.leftover_bytes, 0U);
    EXPECT_EQ(result.input_bytes, input.size());
  }
}

TEST_P(ReaderTest, ReadsAFileAndStandardInput) {
  const auto messages = some_messages(500);
  const TemporaryFile file(gzip(stream_of(messages)));
  Reader from_file(file.path(), options);
  const Result result = read_all(from_file);
  EXPECT_EQ(result.messages, messages);
  EXPECT_EQ(result.report.end, StreamEnd::kComplete);

  const int saved = ::dup(STDIN_FILENO);
  const int opened = ::open(file.path().c_str(), O_RDONLY);
  ASSERT_GE(opened, 0);
  ASSERT_EQ(::dup2(opened, STDIN_FILENO), STDIN_FILENO);
  ::close(opened);
  {
    Reader from_stdin("-", options);
    const Result piped = read_all(from_stdin);
    EXPECT_EQ(piped.messages, messages);
    EXPECT_EQ(piped.report.end, StreamEnd::kComplete);
  }
  EXPECT_NE(::fcntl(STDIN_FILENO, F_GETFD), -1) << "standard input was closed";
  if (saved >= 0) {
    ::dup2(saved, STDIN_FILENO);
    ::close(saved);
  }
}

TEST_P(ReaderTest, FileThatCannotBeOpenedThrows) {
  try {
    Reader reader("/no/such/file.gz", options);
    FAIL() << "nothing was thrown";
  } catch (const std::system_error& error) {
    EXPECT_EQ(error.code(), std::errc::no_such_file_or_directory);
    EXPECT_NE(std::string(error.what()).find("/no/such/file.gz"), std::string::npos);
  }
}

TEST_P(ReaderTest, TruncatedGzipStopsAtLastCompleteMessage) {
  const auto messages = some_messages(2000);
  const Bytes zipped = gzip(stream_of(messages));
  const Result result = read_all(first(zipped, zipped.size() / 2));
  EXPECT_EQ(result.report.end, StreamEnd::kTruncated);
  EXPECT_GT(result.messages.size(), 500U);
  EXPECT_LT(result.messages.size(), 1500U);
  expect_first_messages(result, messages);
}

TEST_P(ReaderTest, EveryCutNearTheEndOfAGzipFileIsTruncated) {
  const auto messages = some_messages(300);
  const Bytes zipped = gzip(stream_of(messages));
  std::size_t before = 0;
  for (std::size_t size = zipped.size() - 200; size < zipped.size(); ++size) {
    SCOPED_TRACE(zipped.size() - size);
    const Result result = read_all(first(zipped, size));
    EXPECT_EQ(result.report.end, StreamEnd::kTruncated);
    expect_first_messages(result, messages);
    EXPECT_GE(result.messages.size(), before) << "a longer file gave fewer messages";
    before = result.messages.size();
    if (size + 8 >= zipped.size()) {
      // Only the checksum is cut. All the messages are there, but nothing proves they are right.
      EXPECT_EQ(result.messages.size(), messages.size());
    }
  }
}

TEST_P(ReaderTest, CutGzipFileGivesTheSameMessagesWithEveryBlockSize) {
  // This compresses so well that a few bytes of input become many messages, and most of them don't
  // fit in a small block. They must still come out after the input has ended.
  const std::vector<Bytes> messages(5000, Bytes(19, std::byte{'D'}));
  const Bytes zipped = gzip(stream_of(messages));
  ASSERT_LT(zipped.size(), 1000U);
  std::size_t most = 0;
  for (std::size_t size = 20; size < zipped.size(); ++size) {
    SCOPED_TRACE(size);
    const Result large = read_all(first(zipped, size));
    const Result small = read_all(first(zipped, size), 5);
    EXPECT_EQ(small.messages.size(), large.messages.size());
    EXPECT_EQ(small.report.leftover_bytes, large.report.leftover_bytes);
    EXPECT_EQ(small.report.end, StreamEnd::kTruncated);
    most = std::max(most, large.messages.size());
  }
  EXPECT_EQ(most, messages.size());
}

TEST_P(ReaderTest, EveryCutAtTheStartOfAGzipFileIsTruncated) {
  const Bytes zipped = gzip(stream_of(some_messages(300)));
  for (std::size_t size = 0; size < 100; ++size) {
    SCOPED_TRACE(size);
    EXPECT_EQ(read_all(first(zipped, size)).report.end, StreamEnd::kTruncated);
  }
}

TEST_P(ReaderTest, EveryCutOfAPlainFileGivesOnlyWholeMessages) {
  const auto messages = some_messages(24);
  const Bytes plain = stream_of(messages);
  std::size_t whole = 0;
  std::size_t whole_bytes = 0;
  for (std::size_t size = 1; size <= plain.size(); ++size) {
    SCOPED_TRACE(size);
    if (size == whole_bytes + 2 + messages[whole].size()) {
      whole_bytes = size;
      ++whole;
    }
    const Result result = read_all(first(plain, size));
    EXPECT_EQ(result.messages.size(), whole);
    expect_first_messages(result, messages);
    EXPECT_EQ(result.report.leftover_bytes, size - whole_bytes);
    EXPECT_EQ(result.report.end,
              size == whole_bytes ? StreamEnd::kComplete : StreamEnd::kTruncated);
  }
  EXPECT_EQ(whole, messages.size());
}

TEST_P(ReaderTest, WrongChecksumOrSizeIsDamaged) {
  const auto messages = some_messages(300);
  const Bytes zipped = gzip(stream_of(messages));
  // The trailer has the checksum in 4 bytes and then the size in 4.
  for (std::size_t from_end = 1; from_end <= 8; ++from_end) {
    SCOPED_TRACE(from_end);
    Bytes damaged = zipped;
    damaged[damaged.size() - from_end] ^= std::byte{1};
    const Result result = read_all(damaged);
    EXPECT_EQ(result.report.end, StreamEnd::kDamaged);
    EXPECT_EQ(result.messages, messages);
  }
}

TEST_P(ReaderTest, FlippedBitNeverGivesWrongMessagesAndACleanEnd) {
  const auto messages = some_messages(300);
  const Bytes zipped = gzip(stream_of(messages));
  std::size_t harmless = 0;
  // Bytes 4 to 9 of the header hold a time, a hint and the system, which nothing checks.
  for (std::size_t i = 10; i < zipped.size(); ++i) {
    SCOPED_TRACE(i);
    Bytes damaged = zipped;
    damaged[i] ^= std::byte{0x10};
    const Result result = read_all(damaged);
    if (result.report.end == StreamEnd::kComplete) {
      EXPECT_EQ(result.messages, messages);
      ++harmless;
    }
  }
  // The format has a few unused bits, in front of stored blocks and before the trailer.
  EXPECT_LE(harmless, 5U);
}

TEST_P(ReaderTest, SeveralGzipPartsAreOneStream) {
  const auto messages = some_messages(400);
  const Bytes plain = stream_of(messages);
  // The parts meet in the middle of a message.
  const std::size_t middle = plain.size() / 2 + 1;
  const Bytes one = gzip(std::span(plain).first(middle));
  const Bytes two = gzip(std::span(plain).subspan(middle));
  const Bytes both = one + two;
  for (const std::size_t at_once : {std::size_t{1}, std::size_t{7}, both.size()}) {
    SCOPED_TRACE(at_once);
    const Result result = read_all(std::make_unique<DripSource>(both, at_once));
    EXPECT_EQ(result.messages, messages);
    EXPECT_EQ(result.report.end, StreamEnd::kComplete);
    EXPECT_EQ(result.input_bytes, both.size());
  }
  // Cut inside the second header, which is 10 bytes long.
  for (std::size_t extra = 1; extra < 12; ++extra) {
    SCOPED_TRACE(extra);
    const Result result = read_all(first(both, one.size() + extra));
    EXPECT_EQ(result.report.end, StreamEnd::kTruncated);
    expect_first_messages(result, messages);
  }
}

TEST_P(ReaderTest, ZerosAfterGzipDataArePaddingAndAnythingElseIsDamage) {
  const auto messages = some_messages(50);
  const Bytes zipped = gzip(stream_of(messages));
  const Result padded = read_all(zipped + Bytes(1000));
  EXPECT_EQ(padded.messages, messages);
  EXPECT_EQ(padded.report.end, StreamEnd::kComplete);

  const Result followed = read_all(zipped + wire("'not gzip at all'"));
  EXPECT_EQ(followed.messages, messages);
  EXPECT_EQ(followed.report.end, StreamEnd::kDamaged);
}

TEST_P(ReaderTest, UnfinishedMessageInAWholeGzipFileIsTruncated) {
  const auto messages = some_messages(10);
  const Result result = read_all(gzip(stream_of(messages) + wire("0024 'A' 0001")));
  EXPECT_EQ(result.messages, messages);
  EXPECT_EQ(result.report.end, StreamEnd::kTruncated);
  EXPECT_EQ(result.report.leftover_bytes, 5U);
}

TEST_P(ReaderTest, LengthBeyondTheEndIsTruncated) {
  const Result result = read_all(wire("0001 'S' FFFF 'A'"));
  EXPECT_EQ(result.messages, std::vector<Bytes>{wire("'S'")});
  EXPECT_EQ(result.report.end, StreamEnd::kTruncated);
  EXPECT_EQ(result.report.leftover_bytes, 3U);
}

TEST_P(ReaderTest, LongestPossibleMessageFits) {
  const std::vector<Bytes> messages = {Bytes(0xFFFF, std::byte{'z'}), wire("'S' 01"),
                                       Bytes(0xFFFF, std::byte{'y'})};
  for (const std::size_t block_size : {std::size_t{1}, std::size_t{1000}, std::size_t{1} << 20}) {
    SCOPED_TRACE(block_size);
    const Result result = read_all(stream_of(messages), block_size);
    EXPECT_EQ(result.messages, messages);
    EXPECT_EQ(result.report.end, StreamEnd::kComplete);
  }
}

TEST_P(ReaderTest, LengthOfZeroIsAnEndMarker) {
  const auto messages = some_messages(10);
  const Bytes marked = stream_of(messages) + wire("0000");
  for (const Bytes& input : {marked, gzip(marked), marked + Bytes(5000)}) {
    for (const std::size_t block_size : {std::size_t{1}, std::size_t{3}, std::size_t{1} << 20}) {
      const Result result = read_all(input, block_size);
      EXPECT_EQ(result.messages, messages);
      EXPECT_EQ(result.report.end, StreamEnd::kComplete);
      EXPECT_EQ(result.report.leftover_bytes, 0U);
      EXPECT_EQ(result.input_bytes, input.size());
    }
  }
}

TEST_P(ReaderTest, DataAfterTheEndMarkerIsDamage) {
  const auto messages = some_messages(10);
  const Bytes more = stream_of(messages);
  const Bytes input = more + wire("0000") + more;
  for (const std::size_t block_size : {std::size_t{1}, std::size_t{3}, std::size_t{1} << 20}) {
    const Result result = read_all(input, block_size);
    EXPECT_EQ(result.messages, messages);
    EXPECT_EQ(result.report.end, StreamEnd::kDamaged);
    EXPECT_EQ(result.report.leftover_bytes, more.size());
  }
}

TEST_P(ReaderTest, ChecksumIsCheckedAfterTheEndMarkerToo) {
  const auto messages = some_messages(300);
  const Bytes zipped = gzip(stream_of(messages) + wire("0000"));
  EXPECT_EQ(read_all(first(zipped, zipped.size() - 1)).report.end, StreamEnd::kTruncated);
  Bytes damaged = zipped;
  damaged[damaged.size() - 8] ^= std::byte{1};
  EXPECT_EQ(read_all(damaged).report.end, StreamEnd::kDamaged);
}

TEST_P(ReaderTest, NoInputAtAllIsTruncatedButAnEmptyGzipFileIsComplete) {
  EXPECT_EQ(read_all(Bytes{}).report.end, StreamEnd::kTruncated);
  const Result result = read_all(gzip({}));
  EXPECT_EQ(result.report.end, StreamEnd::kComplete);
  EXPECT_EQ(result.report.messages, 0U);
}

TEST_P(ReaderTest, ReadErrorIsNotAnEndOfTheStream) {
  const auto messages = some_messages(300);
  const Bytes plain = stream_of(messages);
  for (const Bytes& input : {plain, gzip(plain), Bytes{}, wire("1f"), wire("1f8b")}) {
    const Result result = read_all(std::make_unique<BrokenSource>(input));
    EXPECT_EQ(result.report.end, StreamEnd::kReadError);
    EXPECT_EQ(result.report.error, std::errc::io_error);
    expect_first_messages(result, messages);
  }
  // Opening a folder works. Reading it doesn't.
  Reader folder(std::filesystem::temp_directory_path().string(), options);
  const Result result = read_all(folder);
  EXPECT_EQ(result.report.end, StreamEnd::kReadError);
  EXPECT_EQ(result.report.error, std::errc::is_a_directory);
}

TEST_P(ReaderTest, BlockAndReadSizesMakeNoDifference) {
  const auto messages = some_messages(60);
  const Bytes plain = stream_of(messages);
  const Bytes zipped = gzip(plain);
  for (std::size_t size = 1; size <= 300; ++size) {
    SCOPED_TRACE(size);
    for (const Bytes& input : {plain, zipped}) {
      const Result blocks = read_all(input, size);
      EXPECT_EQ(blocks.messages, messages);
      EXPECT_EQ(blocks.report.end, StreamEnd::kComplete);
      const Result drips = read_all(std::make_unique<DripSource>(input, size));
      EXPECT_EQ(drips.messages, messages);
      EXPECT_EQ(drips.report.end, StreamEnd::kComplete);
    }
  }
}

// The same gzip part again and again. It takes no memory of its own, however long it is.
class RepeatingSource final : public ByteSource {
 public:
  RepeatingSource(Bytes part, std::size_t times) : part_(std::move(part)), times_(times) {}

 private:
  std::size_t do_read(std::span<std::byte> out) override {
    if (at_ == part_.size()) {
      at_ = 0;
      --times_;
    }
    if (times_ == 0) return 0;
    const std::size_t size = std::min(out.size(), part_.size() - at_);
    std::copy_n(part_.data() + at_, size, out.data());
    at_ += size;
    return size;
  }
  Bytes part_;
  std::size_t times_;
  std::size_t at_ = 0;
};

std::uint64_t peak_memory() {
  rusage usage{};
  getrusage(RUSAGE_SELF, &usage);
#ifdef __APPLE__
  return static_cast<std::uint64_t>(usage.ru_maxrss);  // bytes here, KiB everywhere else
#else
  return static_cast<std::uint64_t>(usage.ru_maxrss) * 1024U;
#endif
}

TEST_P(ReaderTest, MemoryStaysFlatOnAGigabyte) {
  constexpr std::uint64_t kGigabyte = std::uint64_t{1} << 30;
  const Bytes message(38, std::byte{'A'});
  constexpr std::size_t kMessages = 100'000;
  Bytes part;
  for (std::size_t i = 0; i < kMessages; ++i) append_message(part, message);
  const std::size_t times = kGigabyte / part.size() + 1;

  Reader reader(std::make_unique<RepeatingSource>(gzip(part), times), options);
  // Warm up on the first tenth, so that every buffer has been used once.
  std::uint64_t messages = 0;
  while (messages < kMessages * times / 10 && !reader.next().empty()) ++messages;
  const std::uint64_t before = peak_memory();
  while (!reader.next().empty()) ++messages;

  EXPECT_EQ(messages, kMessages * times);
  EXPECT_EQ(reader.report().end, StreamEnd::kComplete);
  EXPECT_GE(reader.report().bytes, kGigabyte);
  EXPECT_LT(peak_memory() - before, std::uint64_t{1} << 20);
}

}  // namespace
