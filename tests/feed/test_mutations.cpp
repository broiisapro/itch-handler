#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iomanip>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#include "../../fuzz/checks.hpp"
#include "gzip.hpp"
#include "samples.hpp"

namespace {

using itchgen::Bytes;

// Damages good input in small random ways. The seed is fixed, so every run and every machine gets
// the same input. The fuzz targets search much further with the same checks.
class Mutator {
 public:
  explicit Mutator(std::uint64_t seed) : random_(seed) {}

  // A number below `limit`, which must not be 0.
  std::size_t below(std::size_t limit) { return static_cast<std::size_t>(random_() % limit); }

  void mutate(Bytes& bytes) {
    for (std::size_t changes = 1 + below(3); changes > 0 && !bytes.empty(); --changes) {
      const std::size_t at = below(bytes.size());
      const auto place = bytes.begin() + static_cast<std::ptrdiff_t>(at);
      const std::size_t size = 1 + below(std::min<std::size_t>(bytes.size() - at, 40));
      const auto end = place + static_cast<std::ptrdiff_t>(size);
      switch (below(6)) {
        case 0:
          *place ^= std::byte{1} << below(8);
          break;
        case 1:
          *place = static_cast<std::byte>(below(256));
          break;
        case 2:
          bytes.erase(place, end);
          break;
        case 3:
          bytes.resize(at);
          break;
        case 4: {
          const Bytes again(place, end);
          bytes.insert(end, again.begin(), again.end());
          break;
        }
        default:
          std::fill(place, end, below(2) == 0 ? std::byte{0} : std::byte{0xFF});
          break;
      }
    }
  }

 private:
  std::mt19937_64 random_;
};

std::string hex(const Bytes& bytes) {
  std::ostringstream text;
  text << std::hex << std::setfill('0');
  for (const std::byte b : bytes) text << std::setw(2) << std::to_integer<int>(b);
  return text.str();
}

TEST(Mutations, DecoderHoldsForDamagedMessages) {
  std::uint8_t next = 0;
  const std::vector<Bytes> samples = one_of_each(next);
  for (const Bytes& sample : samples) ASSERT_EQ(check_decoder(sample), "");
  Mutator mutator(20191230);
  for (int round = 0; round < 100'000; ++round) {
    Bytes body = samples[mutator.below(samples.size())];
    mutator.mutate(body);
    body.shrink_to_fit();
    ASSERT_EQ(check_decoder(body), "") << "round " << round << ": " << hex(body);
  }
}

TEST(Mutations, ReaderHoldsForDamagedStreams) {
  std::uint8_t next = 0;
  const std::vector<Bytes> messages = one_of_each(next);
  Mutator mutator(20251209);
  for (int round = 0; round < 3'000; ++round) {
    Bytes input;
    for (std::size_t count = 1 + mutator.below(30); count > 0; --count) {
      itchgen::append_bytes(input, messages[mutator.below(messages.size())]);
    }
    if (mutator.below(4) == 0) itchgen::append_bytes(input, {});
    if (mutator.below(2) == 0) input = gzip(input);
    ASSERT_EQ(check_reader(input), "") << "round " << round << ", undamaged: " << hex(input);
    mutator.mutate(input);
    ASSERT_EQ(check_reader(input), "") << "round " << round << ": " << hex(input);
  }
}

}  // namespace
