#include "itch_cli/listen.hpp"

#include <CLI/CLI.hpp>
#include <charconv>
#include <cstdint>
#include <string>
#include <string_view>
#include <system_error>

namespace itch::cli {
namespace {

// Takes the host and the port out of "udp://host:port". Messages are asked for again on the next
// port up, so the highest port number there is leaves no room.
void read_address(const std::string& url, net::ListenerOptions& network) {
  const auto refuse = [&] {
    throw CLI::ValidationError("--mold", "not an address as udp://HOST:PORT: " + url);
  };
  constexpr std::string_view kScheme = "udp://";
  const std::size_t colon = url.rfind(':');
  if (!url.starts_with(kScheme) || colon <= kScheme.size()) {
    refuse();
  }
  const char* const first = url.data() + colon + 1;
  const char* const last = url.data() + url.size();
  std::uint16_t port = 0;
  const auto [end, error] = std::from_chars(first, last, port);
  if (error != std::errc{} || end != last || port == 0 || port == UINT16_MAX) {
    refuse();
  }
  network.host = url.substr(kScheme.size(), colon - kScheme.size());
  network.stream_port = port;
  network.request_port = static_cast<std::uint16_t>(port + 1);
}

}  // namespace

CLI::App* add_listen_command(CLI::App& app, ListenOptions& options) {
  CLI::App* listen = app.add_subcommand(
      "listen", "Receive a stream as MoldUDP64 packets and write what replay would");
  listen
      ->add_option_function<std::string>(
          "--mold",
          [&options](const std::string& url) {
            read_address(url, options.network);
            options.replay.input = url;
          },
          "The sender; it is asked for messages again on the next port")
      ->required()
      ->type_name("udp://HOST:PORT");
  add_output_options(*listen, options.replay);
  listen
      ->add_option("--loss", options.network.disturbance.loss,
                   "Share of arriving packets to drop on purpose (0)")
      ->check(CLI::Range(0.0, 1.0))
      ->type_name("SHARE");
  listen->add_option("--seed", options.network.disturbance.seed,
                     "The same seed drops the same packets (1)");
  return listen;
}

}  // namespace itch::cli
