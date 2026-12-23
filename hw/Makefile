# The hardware parser, simulated with Verilator. Nothing here runs on a real chip.
#
#   make sim     lint, build and run the test bench
#   make lint    lint only, where any warning fails

VERILATOR ?= verilator
BUILD := obj_dir

.PHONY: sim lint clean

sim: lint $(BUILD)/sim/Vitch_parser
	$(BUILD)/sim/Vitch_parser

lint:
	$(VERILATOR) --lint-only -Wall itch_parser.sv

$(BUILD)/sim/Vitch_parser: itch_parser.sv tb_parser.cpp Makefile
	@mkdir -p $(BUILD)
	$(VERILATOR) --cc --exe --build -j 3 -Wall --Mdir $(BUILD)/sim -CFLAGS "-std=c++20" \
		itch_parser.sv tb_parser.cpp

clean:
	rm -rf $(BUILD)
