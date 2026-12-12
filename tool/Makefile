# SPDX-License-Identifier: MIT
# Offline bench reconciliation tool — C++17, single-core friendly.
# make ships a built-in CXX=g++ default; only substitute clang++ when the
# variable comes from that default so an explicit command-line CXX still wins.
ifeq ($(origin CXX),default)
CXX := clang++
endif
CXXSTD := -std=c++17
CXXFLAGS := $(CXXSTD) -O2 -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion -D_GNU_SOURCE -Isrc
LDFLAGS :=

SRCS := src/main.cpp src/model.cpp src/loader.cpp src/physics.cpp \
        src/firmware.cpp src/booking.cpp src/report.cpp src/stress.cpp
OBJS := $(SRCS:src/%.cpp=build/%.o)
BIN := build/offline-recon

.PHONY: all clean test
all: $(BIN)

$(BIN): $(OBJS)
	$(CXX) $(OBJS) -o $@ $(LDFLAGS)

build/%.o: src/%.cpp | build
	$(CXX) $(CXXFLAGS) -c $< -o $@

build:
	mkdir -p build

clean:
	rm -rf build

test: $(BIN)
	sh tool_test.sh
