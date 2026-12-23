#pragma once

#include <string>

#include "itch/net/listener.hpp"
#include "itch_cli/options.hpp"

namespace CLI {
class App;
}

namespace itch::cli {

struct ListenOptions {
  // What to write, as for replay. `input` holds the address given to --mold, to name it in
  // messages.
  ReplayOptions replay{};
  // Where the sender is, and what to do to arriving packets on purpose.
  net::ListenerOptions network{};
};

// Adds `listen` to the command line. Parsing fills `options`.
CLI::App* add_listen_command(CLI::App& app, ListenOptions& options);

}  // namespace itch::cli
