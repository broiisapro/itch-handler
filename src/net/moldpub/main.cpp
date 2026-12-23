#include <CLI/CLI.hpp>
#include <atomic>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <string>

#include "itch/feed/reader.hpp"
#include "itch/net/mold.hpp"
#include "itch/net/publisher.hpp"

namespace {

using itch::net::Publisher;

constexpr int kFailed = 1;
constexpr int kWrongUsage = 2;

std::atomic<Publisher*> running = nullptr;
static_assert(std::atomic<Publisher*>::is_always_lock_free, "a signal handler uses it");

void stop_running(int /*signal*/) {
  if (Publisher* publisher = running) {
    publisher->stop();
  }
}

int publish(const std::string& input, const itch::net::PublisherOptions& options) {
  itch::feed::Reader reader(input);
  Publisher publisher(options, reader);
  running = &publisher;
  std::signal(SIGINT, stop_running);
  std::signal(SIGTERM, stop_running);
  std::cerr << "moldpub: waiting for a listener on UDP " << options.host << ":"
            << publisher.stream_port() << ", requests on " << publisher.request_port() << std::endl;

  const Publisher::Outcome outcome = publisher.run();
  running = nullptr;
  const auto& counts = publisher.counts();
  std::cerr << "moldpub: sent " << counts.messages << " messages in " << counts.packets
            << " packets, answered " << counts.requests - counts.requests_refused << " of "
            << counts.requests << " requests" << std::endl;
  const auto& report = reader.report();
  switch (outcome) {
    case Publisher::Outcome::kFinished:
      if (report.end != itch::feed::StreamEnd::kComplete) {
        std::cerr << "moldpub: " << input << ": the input is " << report.end << std::endl;
      }
      return 0;
    case Publisher::Outcome::kStopped:
      std::cerr << "moldpub: stopped" << std::endl;
      return 0;
    case Publisher::Outcome::kMessageTooLong:
      std::cerr << "moldpub: " << input << ": message " << counts.messages + 1
                << " doesn't fit in a packet" << std::endl;
      return kFailed;
    case Publisher::Outcome::kBadInput:
      break;
  }
  std::cerr << "moldpub: " << input << ": the input is " << report.end;
  if (report.error) {
    std::cerr << " (" << report.error.message() << ")";
  }
  std::cerr << " after " << report.messages << " messages" << std::endl;
  return kFailed;
}

}  // namespace

int main(int argc, char** argv) {
  std::string input;
  std::string session = "ITCH";
  std::size_t history_mb = 256;
  itch::net::PublisherOptions options;

  CLI::App app{"Sends a file of ITCH messages over UDP, as MoldUDP64 packets, to one listener."};
  app.add_option("input", input, "The file, gzip or plain, or - for standard input")->required();
  app.add_option("--bind", options.host, "The address to listen on")->capture_default_str();
  app.add_option("--stream-port", options.stream_port, "Where a listener says hello; 0 for any")
      ->capture_default_str();
  app.add_option("--request-port", options.request_port,
                 "Where it asks for messages again; 0 for any")
      ->capture_default_str();
  app.add_option("--session", session, "Name of the session, up to 10 characters")
      ->capture_default_str();
  app.add_option("--rate", options.packets_per_second, "Packets a second; 0 for no limit")
      ->check(CLI::NonNegativeNumber)
      ->capture_default_str();
  app.add_option("--history-mb", history_mb, "How much of the stream can be asked for again")
      ->check(CLI::Range(std::size_t{1}, std::size_t{1} << 20))
      ->capture_default_str();
  app.add_option("--loss", options.disturbance.loss, "Share of packets to lose on purpose")
      ->check(CLI::Range(0.0, 1.0))
      ->capture_default_str();
  app.add_option("--reorder", options.disturbance.reorder, "Share to send late")
      ->check(CLI::Range(0.0, 1.0))
      ->capture_default_str();
  app.add_option("--duplicate", options.disturbance.duplicate, "Share to send twice")
      ->check(CLI::Range(0.0, 1.0))
      ->capture_default_str();
  app.add_option("--seed", options.disturbance.seed, "The same seed hits the same packets")
      ->capture_default_str();
  try {
    app.parse(argc, argv);
  } catch (const CLI::ParseError& error) {
    return app.exit(error) == 0 ? 0 : kWrongUsage;
  }
  if (session.size() > options.session.size()) {
    std::cerr << "moldpub: --session has more than 10 characters" << std::endl;
    return kWrongUsage;
  }
  options.session = itch::net::make_session(session);
  options.history_bytes = history_mb << 20U;

  try {
    return publish(input, options);
  } catch (const std::exception& error) {
    std::cerr << "moldpub: " << error.what() << std::endl;
    return kFailed;
  }
}
