# Convenience commands only. Sources, compiler flags, and tests belong to CMake.
CMAKE ?= cmake
CTEST ?= ctest
JOBS ?= 4
DEBUG_BUILD ?= build/native
PYTHON ?= python3
PROGRESS ?=
PROGRESS_BACKUP ?=
PAK_BINARY ?= build/leaf/pocket-chess
PAK_OUTPUT ?= dist/PocketChess-v$(shell cat VERSION).mlp1.pak.zip
PAK_ARGS ?=

.PHONY: all stockfish debug dev pak backup-progress restore-progress check test check-full check-arm check-all sanitize sanitize-full asan clean deps
all:
	$(CMAKE) -S . -B build/release -DCMAKE_BUILD_TYPE=Release -DPOCKET_FULL_TESTS=OFF $(CMAKE_ARGS)
	$(CMAKE) --build build/release --parallel $(JOBS)
stockfish:
	$(PYTHON) tools/bootstrap_stockfish.py --jobs $(JOBS)
debug:
	$(CMAKE) -S . -B $(DEBUG_BUILD) -DCMAKE_BUILD_TYPE=Debug -DPOCKET_FULL_TESTS=OFF $(CMAKE_ARGS)
	$(CMAKE) --build $(DEBUG_BUILD) --target pocket-chess --parallel $(JOBS)
dev: debug
	./$(DEBUG_BUILD)/pocket-chess $(if $(DEV_CATALOG),--pack "$(DEV_CATALOG)") $(ARGS)
check:
	$(CMAKE) -S . -B $(DEBUG_BUILD) -DCMAKE_BUILD_TYPE=Debug -DPOCKET_FULL_TESTS=OFF $(CMAKE_ARGS)
	$(CMAKE) --build $(DEBUG_BUILD) --target fast-test-binaries --parallel $(JOBS)
	$(CTEST) --test-dir $(DEBUG_BUILD) --parallel $(JOBS) --output-on-failure -L fast
backup-progress:
	$(PYTHON) tools/progress_backup.py backup --progress "$(PROGRESS)" --backup "$(PROGRESS_BACKUP)"
restore-progress:
	$(PYTHON) tools/progress_backup.py restore --progress "$(PROGRESS)" --backup "$(PROGRESS_BACKUP)"
test: check
check-full:
	$(CMAKE) -S . -B build/full -DCMAKE_BUILD_TYPE=Debug -DPOCKET_FULL_TESTS=ON $(CMAKE_ARGS)
	$(CMAKE) --build build/full --parallel $(JOBS)
	$(CTEST) --test-dir build/full --parallel $(JOBS) --output-on-failure
# Package an existing ARM build; never starts the SDK/VM or deploys to a device.
pak:
	$(CMAKE) -S . -B $(DEBUG_BUILD) -DCMAKE_BUILD_TYPE=Debug -DPOCKET_FULL_TESTS=OFF $(CMAKE_ARGS)
	$(CMAKE) --build $(DEBUG_BUILD) --target render-assets --parallel $(JOBS)
	$(PYTHON) tools/package_leaf.py "$(PAK_BINARY)" "$(PAK_OUTPUT)" --rasterizer "$(DEBUG_BUILD)/render-assets" $(PAK_ARGS)
check-arm:
	sh tools/test_leaf_arm.sh
check-all:
	$(MAKE) check-full
	$(MAKE) sanitize-full
	$(MAKE) check-arm
sanitize:
	$(CMAKE) -S . -B build/sanitize -DCMAKE_BUILD_TYPE=Debug -DPOCKET_FULL_TESTS=OFF -DPOCKET_SANITIZERS=undefined -DPOCKET_TEST_SANITIZERS=address,undefined $(CMAKE_ARGS)
	$(CMAKE) --build build/sanitize --target fast-test-binaries --parallel $(JOBS)
	$(CTEST) --test-dir build/sanitize --parallel $(JOBS) --output-on-failure -L fast
sanitize-full:
	$(CMAKE) -S . -B build/sanitize-full -DCMAKE_BUILD_TYPE=Debug -DPOCKET_FULL_TESTS=ON -DPOCKET_SANITIZERS=undefined -DPOCKET_TEST_SANITIZERS=address,undefined $(CMAKE_ARGS)
	$(CMAKE) --build build/sanitize-full --parallel $(JOBS)
	$(CTEST) --test-dir build/sanitize-full --parallel $(JOBS) --output-on-failure
# Optional: full-app ASan can hang with the installed macOS SDL compatibility build.
asan:
	$(CMAKE) -S . -B build/asan -DCMAKE_BUILD_TYPE=Debug -DPOCKET_FULL_TESTS=ON -DPOCKET_SANITIZERS=address,undefined -DPOCKET_TEST_SANITIZERS=address,undefined $(CMAKE_ARGS)
	$(CMAKE) --build build/asan --parallel $(JOBS)
	$(CTEST) --test-dir build/asan --parallel $(JOBS) --output-on-failure
deps:
	python3 tools/fetch_dependencies.py
clean:
	@if test -L build; then echo "Refusing to clean through a symlinked build directory" >&2; exit 1; fi
	@for path in build/engine-export build/puzzle-import/lichess_db_puzzle.csv.zst* build/puzzles-*.sqlite3*; do \
	  if test -e "$$path" || test -L "$$path"; then \
	    echo "Refusing to delete legacy input $$path; move it out of build/ first" >&2; exit 1; \
	  fi; \
	done
	rm -rf -- build
