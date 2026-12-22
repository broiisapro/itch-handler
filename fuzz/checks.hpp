#pragma once

#include <cstddef>
#include <span>
#include <string>

// What must hold for any input at all. Both the fuzz targets and the mutation tests use these.
// They return what went wrong, or an empty string.

// One message without its length. It gives exactly one call, of the right kind, and a decoded
// message encodes to the same bytes again.
std::string check_decoder(std::span<const std::byte> body);

// A whole input, compressed or not. It is read as it is, and again as the content of gzip files: a
// good one, one in two parts, one with a wrong checksum and one that was cut off. The messages and
// the end must be those that a much simpler reader finds, whatever the block size.
std::string check_reader(std::span<const std::byte> input);
