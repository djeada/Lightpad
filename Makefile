# Lightpad - Makefile
# Provides standard targets for building, running, testing, and formatting

.SHELLFLAGS := -eu -o pipefail -c
SHELL := /bin/bash
.DEFAULT_GOAL := help

# Configuration
BUILD_DIR := build
COMPACT_BUILD_DIR ?= $(BUILD_DIR)-compact
BINARY_NAME := Lightpad
DEFAULT_BUILD_TYPE ?= Release
INSTALL_SCRIPT := scripts/install-deps.sh
INSTALL_ARGS ?=
CMAKE ?= $(or $(shell command -v cmake 2>/dev/null),$(shell command -v cmake3 2>/dev/null))
CTEST ?= $(or $(shell command -v ctest 2>/dev/null),$(shell command -v ctest3 2>/dev/null))
BUILD_PARALLELISM ?= $(shell nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)

# Formatting config
CLANG_FORMAT ?= clang-format
FMT_GLOBS := -name "*.cpp" -o -name "*.c" -o -name "*.h" -o -name "*.hpp"
FMT_ROOTS := App tests/unit

# Keep redirected logs readable, including in CI.
ifneq ($(MAKE_TERMOUT),)
ifeq ($(NO_COLOR),)
ESC := $(shell printf '\033')
BOLD := $(ESC)[1m
GREEN := $(ESC)[32m
BLUE := $(ESC)[34m
YELLOW := $(ESC)[33m
RED := $(ESC)[31m
RESET := $(ESC)[0m
endif
endif

# Help target - shows available commands
.PHONY: help
help:
	@echo "$(BOLD)Lightpad - Build System$(RESET)"
	@echo ""
	@echo "$(BOLD)Available targets:$(RESET)"
	@echo "  $(GREEN)install$(RESET)       - Install dependencies via scripts/install-deps.sh"
	@echo "  $(GREEN)check-deps$(RESET)    - Check if dependencies are installed"
	@echo "  $(GREEN)configure$(RESET)     - Configure build with CMake"
	@echo "  $(GREEN)build$(RESET)         - Build the project"
	@echo "  $(GREEN)debug$(RESET)         - Build with debug symbols"
	@echo "  $(GREEN)release$(RESET)       - Build optimized release version"
	@echo "  $(GREEN)compact$(RESET)       - Build the size-optimized app without PDF or WebEngine"
	@echo "  $(GREEN)run$(RESET)           - Run the application"
	@echo "  $(GREEN)test$(RESET)          - Run tests via CTest"
	@echo "  $(GREEN)clean$(RESET)         - Clean build directory"
	@echo "  $(GREEN)rebuild$(RESET)       - Clean and build"
	@echo "  $(GREEN)format$(RESET)        - Format application and unit test C/C++ code"
	@echo "  $(GREEN)format-check$(RESET)  - Verify formatting (CI-friendly)"
	@echo "  $(GREEN)dev$(RESET)           - Install + configure + build"
	@echo "  $(GREEN)all$(RESET)           - Alias for build"
	@echo ""
	@echo "$(BOLD)Examples:$(RESET)"
	@echo "  make install"
	@echo "  make build"
	@echo "  make test"

# Install dependencies
.PHONY: install
install:
	@echo "$(BOLD)$(BLUE)Installing dependencies via $(INSTALL_SCRIPT)...$(RESET)"
	@if [ -f "$(INSTALL_SCRIPT)" ]; then \
		bash "$(INSTALL_SCRIPT)" $(INSTALL_ARGS); \
	else \
		echo "$(RED)$(INSTALL_SCRIPT) not found$(RESET)"; exit 1; \
	fi
	@echo "$(GREEN)✓ Dependency installation finished$(RESET)"

# Check dependencies
.PHONY: check-deps
check-deps:
	@echo "$(BOLD)$(BLUE)Checking dependencies...$(RESET)"
	@missing=0; \
	for cmd in g++ pkg-config; do \
		if ! command -v $$cmd >/dev/null 2>&1; then \
			echo "$(RED)Missing: $$cmd$(RESET)"; \
			missing=1; \
		fi; \
	done; \
	if [ -z "$(CMAKE)" ]; then \
		echo "$(RED)Missing: cmake (or cmake3)$(RESET)"; \
		missing=1; \
	fi; \
	if command -v pkg-config >/dev/null 2>&1; then \
		for package in Qt6Widgets Qt6Network Qt6Test zlib "sqlite3 >= 3.37"; do \
			if ! pkg-config --exists "$$package"; then \
				echo "$(RED)Missing development package: $$package$(RESET)"; \
				missing=1; \
			fi; \
		done; \
	fi; \
	if [ $$missing -eq 0 ]; then \
		echo "$(GREEN)✓ All required tools found$(RESET)"; \
	else \
		echo "$(YELLOW)Hint: run 'make install' to install the default Qt6 toolchain$(RESET)"; \
		exit 1; \
	fi

# Create build directory
.PHONY: build-dir
build-dir:
	@mkdir -p "$(BUILD_DIR)"

.PHONY: require-cmake require-ctest
require-cmake:
	@if [ -z "$(CMAKE)" ]; then \
		echo "$(RED)CMake was not found on PATH.$(RESET)"; \
		echo "$(YELLOW)Run 'make install' or install CMake 3.16+ manually.$(RESET)"; \
		exit 127; \
	fi

require-ctest:
	@if [ -z "$(CTEST)" ]; then \
		echo "$(RED)CTest was not found on PATH.$(RESET)"; \
		echo "$(YELLOW)CTest is normally installed with CMake. Run 'make install' first.$(RESET)"; \
		exit 127; \
	fi

# Configure build with CMake
.PHONY: configure
configure: build-dir require-cmake
	@echo "$(BOLD)$(BLUE)Configuring build with CMake...$(RESET)"
	@"$(CMAKE)" -S . -B "$(BUILD_DIR)" -DCMAKE_BUILD_TYPE=$(DEFAULT_BUILD_TYPE) -DBUILD_TESTS=ON
	@echo "$(GREEN)✓ Configuration complete$(RESET)"

# Build the project
.PHONY: build
build: configure
	@echo "$(BOLD)$(BLUE)Building project...$(RESET)"
	@"$(CMAKE)" --build "$(BUILD_DIR)" --parallel $(BUILD_PARALLELISM)
	@echo "$(GREEN)✓ Build complete$(RESET)"

# Build everything (alias for build)
.PHONY: all
all: build

.PHONY: debug release
debug: DEFAULT_BUILD_TYPE := Debug
release: DEFAULT_BUILD_TYPE := Release
debug release: build

# A separate cache keeps the normal build's features and test targets intact.
.PHONY: compact
compact: require-cmake
	@"$(CMAKE)" -S . -B "$(COMPACT_BUILD_DIR)" -DCMAKE_BUILD_TYPE=MinSizeRel \
		-DBUILD_TESTS=OFF -DENABLE_PDF_SUPPORT=OFF -DENABLE_WEBENGINE=OFF
	@"$(CMAKE)" --build "$(COMPACT_BUILD_DIR)" --config MinSizeRel \
		--target Lightpad --parallel $(BUILD_PARALLELISM)

# Run the application
.PHONY: run
run: build
	@echo "$(BOLD)$(BLUE)Running Lightpad...$(RESET)"
	@BIN_PATH="$(BUILD_DIR)/App/$(BINARY_NAME)"; \
	if [ ! -x "$$BIN_PATH" ]; then \
		BIN_PATH="$(BUILD_DIR)/$(BINARY_NAME)"; \
	fi; \
	if [ ! -x "$$BIN_PATH" ]; then \
		BIN_PATH="$(BUILD_DIR)/App/$(BINARY_NAME).app/Contents/MacOS/$(BINARY_NAME)"; \
	fi; \
	if [ ! -x "$$BIN_PATH" ]; then \
		echo "$(RED)$(BINARY_NAME) not found in build output$(RESET)"; \
		exit 127; \
	fi; \
	"$$BIN_PATH"

# Run tests
.PHONY: test
test: build require-ctest
	@echo "$(BOLD)$(BLUE)Running tests...$(RESET)"
	@"$(CTEST)" --test-dir "$(BUILD_DIR)" --output-on-failure

# Clean build directory
.PHONY: clean
clean:
	@echo "$(BOLD)$(YELLOW)Cleaning build directory...$(RESET)"
	@rm -rf -- "$(BUILD_DIR)"
	@echo "$(GREEN)✓ Clean complete$(RESET)"

# Rebuild (clean + build)
.PHONY: rebuild
rebuild: clean
	@$(MAKE) build

# Development setup (install + configure + build)
.PHONY: dev
dev: install
	@$(MAKE) build
	@echo "$(GREEN)✓ Development environment ready!$(RESET)"

# ---- Formatting ----
.PHONY: format format-check

format: FMT_FLAGS := -i
format-check: FMT_FLAGS := --dry-run -Werror
format format-check:
	@command -v "$(CLANG_FORMAT)" >/dev/null 2>&1 || { \
		echo "$(RED)$(CLANG_FORMAT) not found. Please install clang-format.$(RESET)"; exit 1; \
	}
	@find $(FMT_ROOTS) \
		\( -path App/libs -o -path App/templates \) -prune -o \
		-type f \( $(FMT_GLOBS) \) -exec "$(CLANG_FORMAT)" --style=file $(FMT_FLAGS) {} +
