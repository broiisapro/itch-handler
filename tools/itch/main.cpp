#include <exception>
#include <iostream>

#include "itch/book/book_builder.hpp"
#include "itch_cli/run.hpp"

int main(int argc, char** argv) {
  try {
    return itch::cli::run<itch::book::BookBuilder>(argc, argv, std::cout, std::cerr);
  } catch (const std::exception& error) {  // such as running out of memory
    std::cerr << "itch: " << error.what() << '\n';
    return itch::cli::kFailed;
  }
}
