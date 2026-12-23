# The hardware parser, simulated with Verilator. Nothing here runs on a real chip.
#
#   make sim                          lint, build and run the test bench
#   make compare INPUT=<file>         the parser against the C++ decoder, on a file, gzipped or not
#   make compare-check INPUT=<file>   the same, and then with one bit of the parser wrong, which
#                                     must be noticed
#   make report                       clocks for each message type and messages a second, on a
#                                     made-up day or on INPUT=<file>, at CLOCK_MHZ (125)
#   make report-check                 the report on a short stream, against a table made by hand,
#                                     and on a damaged file, which it must refuse
#   make lint                         lint only, where any warning fails
#
# compare needs the itch program and the reports need itchgen, both built from the folder above.
# INPUT, ITCH and ITCHGEN are whole paths, or start at the folder above, as the other commands of
# the repository do.

VERILATOR ?= verilator
BUILD := obj_dir
ITCH ?= build/release/itch
INPUT ?=
ITCHGEN ?= build/release/itchgen
CLOCK_MHZ ?= 125

# A path that doesn't exist from here is meant from the top of the repository.
from_top = $(if $(filter /%,$(1))$(wildcard $(1)),$(1),../$(1))
input := $(call from_top,$(INPUT))
itch := $(call from_top,$(ITCH))
itchgen := $(call from_top,$(ITCHGEN))

# The sources are given with their whole paths: Verilator 5.020, as in Ubuntu 24.04, looks for a
# relative C++ file from the build folder.
verilate = $(VERILATOR) --cc --exe --build -j 3 -Wall -CFLAGS "-std=c++20" -LDFLAGS -lz

.PHONY: sim lint compare compare-check report report-check need-input need-itchgen clean

sim: lint $(BUILD)/sim/Vitch_parser
	$(BUILD)/sim/Vitch_parser

lint:
	$(VERILATOR) --lint-only -Wall itch_parser.sv

$(BUILD)/sim/Vitch_parser: itch_parser.sv tb_parser.cpp Makefile
	@mkdir -p $(BUILD)
	$(verilate) --Mdir $(BUILD)/sim $(abspath itch_parser.sv tb_parser.cpp)

$(BUILD)/compare/Vitch_parser: itch_parser.sv compare.cpp harness.hpp Makefile
	@mkdir -p $(BUILD)
	$(verilate) --Mdir $(BUILD)/compare $(abspath itch_parser.sv compare.cpp)

need-input:
	@test -n "$(INPUT)" || { echo "usage: make -C hw compare INPUT=<file>"; exit 2; }
	@test -x "$(itch)" || { echo "no itch program at $(ITCH): build it first, as the README says"; \
		exit 2; }

compare: need-input $(BUILD)/compare/Vitch_parser
	"$(itch)" dump "$(input)" --types A,E,D > $(BUILD)/decoder.txt
	$(BUILD)/compare/Vitch_parser "$(input)" $(BUILD)/decoder.txt

# The wrong parser is a copy with the lowest bit of the price turned over.
$(BUILD)/wrong/itch_parser.sv: itch_parser.sv Makefile
	@grep -q 'message\[35\]};' itch_parser.sv || { echo "nowhere to put the wrong bit"; exit 1; }
	@mkdir -p $(BUILD)/wrong
	sed "s/message\[35\]};/message[35] ^ 8'h01};/" itch_parser.sv > $@

$(BUILD)/wrong/Vitch_parser: $(BUILD)/wrong/itch_parser.sv compare.cpp harness.hpp
	$(verilate) --Mdir $(BUILD)/wrong $(abspath $(BUILD)/wrong/itch_parser.sv compare.cpp)

compare-check: compare $(BUILD)/wrong/Vitch_parser
	@if $(BUILD)/wrong/Vitch_parser "$(input)" $(BUILD)/decoder.txt > $(BUILD)/wrong/said.txt; then \
		echo "a parser with a wrong bit passed"; exit 1; fi
	@grep -q "^hw/sw field match: " $(BUILD)/wrong/said.txt
	@! grep -q "^hw/sw field match: 100%" $(BUILD)/wrong/said.txt
	@echo "with one wrong bit: $$(grep '^hw/sw field match' $(BUILD)/wrong/said.txt)"

$(BUILD)/report/Vitch_parser: itch_parser.sv report.cpp harness.hpp Makefile
	@mkdir -p $(BUILD)
	$(verilate) --Mdir $(BUILD)/report $(abspath itch_parser.sv report.cpp)

need-itchgen:
	@test -x "$(itchgen)" || { echo "no itchgen at $(ITCHGEN): build it first, as the README says"; \
		exit 2; }

# Without INPUT, the made-up day is written anew each time.
report: $(BUILD)/report/Vitch_parser $(if $(INPUT),,need-itchgen)
	@$(if $(INPUT),true,"$(itchgen)" --day --seed 1 --out $(BUILD)/day.itch.gz > /dev/null)
	@$(BUILD)/report/Vitch_parser $(if $(INPUT),"$(input)",$(BUILD)/day.itch.gz) $(CLOCK_MHZ)

report-check: $(BUILD)/report/Vitch_parser need-itchgen
	@mkdir -p $(BUILD)/check
	"$(itchgen)" --scenario report_check.yaml --out $(BUILD)/check/report.itch > /dev/null
	$(BUILD)/report/Vitch_parser $(BUILD)/check/report.itch 125 > $(BUILD)/check/report.txt
	diff -u report_expected.txt $(BUILD)/check/report.txt
	@"$(itchgen)" --day --seed 1 --out $(BUILD)/check/damaged.itch.gz > /dev/null
	@printf '\377\377\377\377\377\377\377\377' | dd of=$(BUILD)/check/damaged.itch.gz bs=1 \
		seek=$$(($$(wc -c < $(BUILD)/check/damaged.itch.gz) / 2)) conv=notrunc 2> /dev/null
	@if $(BUILD)/report/Vitch_parser $(BUILD)/check/damaged.itch.gz 125 \
		> $(BUILD)/check/damaged.txt 2>&1; then echo "the report took a damaged file"; exit 1; fi
	@grep -q "is damaged or unreadable" $(BUILD)/check/damaged.txt
	@echo "a made-up day with bytes overwritten in the middle is refused"

clean:
	rm -rf $(BUILD)
