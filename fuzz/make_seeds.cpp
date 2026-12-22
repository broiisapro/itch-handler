// Writes the inputs that fuzzing starts from: fuzz_seeds <folder> makes <folder>/decoder and
// <folder>/reader.

#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

#include "gzip.hpp"
#include "samples.hpp"

namespace {

void write(const std::filesystem::path& path, const itchgen::Bytes& bytes) {
  std::ofstream file(path, std::ios::binary);
  file.write(reinterpret_cast<const char*>(bytes.data()),
             static_cast<std::streamsize>(bytes.size()));
  file.close();
  if (!file) throw std::runtime_error("can't write " + path.string());
}

void write_seeds(const std::filesystem::path& folder) {
  const auto decoder = folder / "decoder";
  const auto reader = folder / "reader";
  std::filesystem::create_directories(decoder);
  std::filesystem::create_directories(reader);

  std::uint8_t next = 0;
  itchgen::Bytes stream;
  for (const itchgen::Bytes& message : one_of_each(next)) {
    // Named by number: h and H are the same file name on some systems.
    write(decoder / std::to_string(std::to_integer<int>(message[0])), message);
    itchgen::append_bytes(stream, message);
  }
  itchgen::Bytes marked = stream;
  itchgen::append_bytes(marked, {});
  itchgen::Bytes cut(stream.begin(), stream.end() - 5);
  itchgen::Bytes parts = gzip(cut);
  const itchgen::Bytes rest = gzip({stream.end() - 5, stream.end()});
  parts.insert(parts.end(), rest.begin(), rest.end());

  write(reader / "plain", stream);
  write(reader / "marked", marked);
  write(reader / "cut", cut);
  write(reader / "gzip", gzip(stream));
  write(reader / "two_parts", parts);
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr, "usage: fuzz_seeds <folder>\n");
    return 2;
  }
  try {
    write_seeds(argv[1]);
  } catch (const std::exception& error) {
    std::fprintf(stderr, "fuzz_seeds: %s\n", error.what());
    return 1;
  }
  return 0;
}
