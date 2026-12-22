#pragma once

#include <cstdint>
#include <ostream>

#include "itch/output/summary.hpp"

namespace itch::cli {

// What a replay says on the screen. Without `full` (--summary) it only mentions a cut-off input.
// `unexplained` counts the unexplained violations in continuous trading.
void report(std::ostream& out, const output::Summary& summary, std::uint64_t unexplained,
            bool full);

}  // namespace itch::cli
