#pragma once

#include <iosfwd>

namespace itchgen {

// The itchgen command. Returns the exit code: 0 when the file was written.
int run_cli(int argc, const char* const* argv, std::ostream& out, std::ostream& err);

}  // namespace itchgen
