#include <iostream>

#include "itchgen/cli.hpp"

int main(int argc, char** argv) { return itchgen::run_cli(argc, argv, std::cout, std::cerr); }
