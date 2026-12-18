PRESET ?= release-hip
BUILD_DIR := build/$(PRESET)
ROCM_PATH ?= $(firstword $(wildcard /nix/store/*-rocm-merged))
CMAKE ?= cmake
CLANG_FORMAT ?= clang-format
CLANG_TIDY ?= clang-tidy

.PHONY: configure build check format format-check lint test clean

build: configure
	ROCM_PATH="$(ROCM_PATH)" $(CMAKE) --build --preset $(PRESET)

configure:
	ROCM_PATH="$(ROCM_PATH)" $(CMAKE) --preset $(PRESET)

format:
	$(CLANG_FORMAT) -i src/*.hpp src/*.cpp

format-check:
	$(CLANG_FORMAT) --dry-run --Werror src/*.hpp src/*.cpp

lint:
	$(CLANG_TIDY) -p "$(BUILD_DIR)" src/*.cpp

test: build
	ctest --test-dir "$(BUILD_DIR)" --output-on-failure

check: build format-check lint test

clean:
	rm -rf build
