# Convenience Makefile that wraps cmake + ctest + packaging.
#
# This is NOT the legacy 1996 Xlib build (preserved verbatim in original/).
# It is a thin driver around the active CMake build defined in CMakeLists.txt
# and CMakePresets.json so that 'make build' / 'make test' / 'make run' work
# without having to remember the cmake invocations.
#
# Run 'make help' for the full target list.

# --- Configuration ---------------------------------------------------------

BUILD_DIR      ?= build
ASAN_BUILD_DIR ?= build-asan
COVERAGE_DIR   ?= build-coverage
COVERAGE_OPT   ?= -O0
JOBS           ?= $(shell nproc 2>/dev/null || echo 4)
PREFIX         ?= /usr/local

# Files dpkg-buildpackage drops into the source tree.  Both `deb` (after a
# successful build) and `distclean` (unconditional wipe) remove this set —
# keep the list here so the two callers cannot drift.
DPKG_INTERMEDIATES := obj-*/ debian/.debhelper debian/files debian/*.substvars \
                      debian/*.log debian/debhelper-build-stamp \
                      debian/xboing debian/xboing-dbgsym

# Run quietly under cmake's own progress reporting.
.SILENT:

# Phony targets (no on-disk file maps to these names).
.PHONY: help all build configure rebuild test run \
        asan asan-build asan-test \
        clean distclean \
        install uninstall deb deb-lint apt-test lts-deb lts-check dogfood bottle \
        lint format format-check docs-gen docs-pdf study-check study-github \
        cppcheck cppcheck-src cppcheck-tests \
        tidy quality dev-check native-check check ci script-paths coverage-test nix-check \
        audio-literals audio-literals-check sonar-scope sonar-archive sonar-base sonar-revision sonar-coverage changed-coverage formula-coverage \
        golden-screen golden-all golden-bonus golden-bonus-all \
        modern-screen modern-bonus modern-bonus-all bonus-fixtures \
        original-build capture-original golden-gameplay gameplay-pixels visual-check visual-check-setup

# --- Default ---------------------------------------------------------------

# 'make' with no args = 'make help' (safer than building accidentally).
help: ## Show this help.
	echo "XBoing convenience Makefile (wraps cmake + ctest)."
	echo
	echo "Targets:"
	awk 'BEGIN {FS = ":[^#]*## "} \
	     /^[a-zA-Z_-]+:[^#]*## / { printf "  \033[36m%-16s\033[0m %s\n", $$1, $$2 }' \
	     $(MAKEFILE_LIST)
	echo
	echo "Variables (override on command line, e.g. 'make build JOBS=2'):"
	echo "  BUILD_DIR      = $(BUILD_DIR)"
	echo "  ASAN_BUILD_DIR = $(ASAN_BUILD_DIR)"
	echo "  JOBS           = $(JOBS)"
	echo "  PREFIX         = $(PREFIX) (used by 'make install')"

# --- Debug build (default flow) --------------------------------------------

all: build ## Alias for 'build'.

configure: $(BUILD_DIR)/CMakeCache.txt ## Configure (debug preset) if not done.

$(BUILD_DIR)/CMakeCache.txt:
	# -B overrides the preset's hardcoded binaryDir so BUILD_DIR is honored.
	cmake --preset debug -B $(BUILD_DIR)

build: configure ## Build the game and all tests (debug).
	cmake --build $(BUILD_DIR) -j$(JOBS)

rebuild: ## Wipe build/ and build from scratch.
	rm -rf $(BUILD_DIR)
	$(MAKE) build

test: build ## Run the full ctest suite (debug build).
	ctest --test-dir $(BUILD_DIR) --output-on-failure

run: build ## Build and run the game.
	./$(BUILD_DIR)/xboing

run-original: ## Run the preserved 1996 Xlib binary (./original/xboing) with -usedefcmap so it works against a TrueColor X / XWayland server (the 1996 build crashes with BadMatch otherwise).
	./original/xboing -usedefcmap

coverage-test:
	cmake -B $(COVERAGE_DIR) -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Debug -DCMAKE_C_FLAGS="--coverage $(COVERAGE_OPT) -g $(COVERAGE_CPPFLAGS)" -DCMAKE_EXE_LINKER_FLAGS="--coverage" $(COVERAGE_CMAKE_FLAGS)
	cmake --build $(COVERAGE_DIR) -j$(JOBS)
	ctest --test-dir $(COVERAGE_DIR) --output-on-failure --no-tests=error

coverage: coverage-test ## Print line/function/branch summary via gcovr.
	gcovr --root . --filter 'src/' --filter 'include/' --exclude 'tests/' --print-summary $(COVERAGE_DIR)

coverage-html: coverage-test ## Generate a browsable HTML coverage report.
	mkdir -p $(COVERAGE_DIR)/html
	gcovr --root . --filter 'src/' --filter 'include/' --exclude 'tests/' --html-details $(COVERAGE_DIR)/html/index.html $(COVERAGE_DIR)
	@echo "Open $(COVERAGE_DIR)/html/index.html"

# --- Sanitizer build (ASan + UBSan) ----------------------------------------

asan: asan-build ## Configure + build the sanitizer preset.

$(ASAN_BUILD_DIR)/CMakeCache.txt:
	# -B overrides the preset's hardcoded binaryDir so ASAN_BUILD_DIR is honored.
	cmake --preset asan -B $(ASAN_BUILD_DIR)

asan-build: $(ASAN_BUILD_DIR)/CMakeCache.txt
	cmake --build $(ASAN_BUILD_DIR) -j$(JOBS)

asan-test: asan-build ## Run ctest under ASan + UBSan.
	# Only library discovery depends on Nix. Bound every sanitizer run, including native builds.
	if test -n "$$XBOING_SDL3_LIB"; then \
		export LD_LIBRARY_PATH="$$XBOING_SDL3_LIB$${LD_LIBRARY_PATH:+:$$LD_LIBRARY_PATH}"; \
	fi; \
	if test -n "$$XBOING_DYLD_SDL3_LIB"; then \
		export DYLD_LIBRARY_PATH="$$XBOING_DYLD_SDL3_LIB$${DYLD_LIBRARY_PATH:+:$$DYLD_LIBRARY_PATH}"; \
	fi; \
	ctest --test-dir $(ASAN_BUILD_DIR) --output-on-failure --timeout 120 --stop-on-failure

# --- Install / packaging ---------------------------------------------------

install: build ## Install to PREFIX (default /usr/local; override with PREFIX=).
	cmake --install $(BUILD_DIR) --prefix $(PREFIX)

uninstall: ## Best-effort uninstall using install_manifest.txt.
	if [ -f $(BUILD_DIR)/install_manifest.txt ]; then \
	  xargs rm -fv < $(BUILD_DIR)/install_manifest.txt ; \
	else \
	  echo "no install_manifest.txt; nothing to uninstall" ; \
	fi

# A Debian package has to be built against Debian's own libraries.  When
# Homebrew is installed it puts its bin directory at the front of PATH, so
# dpkg-buildpackage picks up Homebrew's cmake and pkg-config, finds
# Homebrew's SDL2 under /home/linuxbrew, and builds a package that only
# works on this machine.  Right now it doesn't even get that far: Homebrew's
# SDL2_mixer asks for fluidsynth, fluidsynth asks for libsystemd, and that
# isn't installed, so the configure step stops.  Take Homebrew out of PATH
# for the package build only -- everything else still uses it.
DEB_PATH := $(shell printf '%s' "$$PATH" | tr ':' '\n' \
              | grep -v -i -e linuxbrew -e homebrew | paste -s -d ':' -)
DEB_PATH := $(if $(DEB_PATH),$(DEB_PATH),/usr/local/bin:/usr/bin:/bin)

deb: ## Build a Debian package via dpkg-buildpackage (.deb lands in ../).
	@test -z "$$XBOING_NIX_SHELL" || { echo 'Build Debian packages outside the XBoing Nix shell or use make lts-deb.' >&2; exit 1; }
	PATH="$(DEB_PATH)" dpkg-buildpackage -us -uc -b
	echo
	name=$$(bash packaging/apt/deb-name.sh) && test -f "../$$name" && echo "Built: ../$$name"
	# Wipe dpkg-buildpackage intermediates now that the .deb is in ../.
	# Runs only on successful builds — make stops on the first failing
	# line, so a failed build leaves obj-*/ in place for debugging.
	rm -rf $(DPKG_INTERMEDIATES)

lts-deb: ## Build the release .deb against Ubuntu 22.04 in Docker.
	docker buildx build --platform linux/amd64 --file packaging/apt/apt.dockerfile \
	    --output type=local,dest=.tmp/lts .

lts-check: lts-deb ## Verify one release package on all supported APT platforms.
	name=$$(bash packaging/apt/deb-name.sh) && bash packaging/apt/test-platforms.sh ".tmp/lts/$$name"

apt-test: ## Verify the built amd64 package upgrades through APT with a disposable key.
	name=$$(bash packaging/apt/deb-name.sh) && bash packaging/apt/test.sh "../$$name"

deb-lint: deb ## Build .deb + run lintian on it (Debian Policy compliance).
	name=$$(bash packaging/apt/deb-name.sh) && lintian "../$$name"
	echo "lintian: clean"

# Requires Homebrew (brew.sh) on PATH — macOS or Linuxbrew. `brew bottle`
# refuses to bottle a --HEAD-only install (Error: Formula has no stable
# version) — a stable url+sha256 formula is mandatory, so this target
# archives the CURRENT working tree's HEAD commit into a local tarball,
# sha256s it, and uses packaging/homebrew/compose-formula.sh (the same
# script release.yml's `bottle`/`smoke-brew` jobs use) to compose a stable
# formula pinned to that local tarball via a file:// url — the same shape
# CI uses, just pointed at a local archive instead of a GitHub tag tarball.
# Uncommitted changes are NOT included (git archive only sees committed
# tree state) — commit locally first if you need to bottle-test a change.
# Then builds --build-bottle (now legal, since the formula has a stable
# url+sha256), uninstalls, pours the built *.bottle.tar.gz fresh, asserts
# the install receipt says poured_from_bottle=true, and runs
# packaging/homebrew/verify-bottle.sh against it — the same pour+verify
# pattern release.yml's `bottle` job uses — so this actually proves the
# bottle runs, not just that it built.
# Deliberately NOT part of `make check`: it needs brew, mutates a local tap
# under $(brew --repository), and is slow.
# Idempotent: removes any tap/keg left behind by a prior run before
# rebuilding, so it can be re-run without manual cleanup. The uninstall
# guard targets the BARE formula name (`xboing`), not the tap-qualified
# one — Homebrew's Cellar keys kegs by bare name, so a keg from an earlier
# run's tap incarnation survives `brew untap` and gets silently reused
# ("already installed, it's just not linked") instead of freshly rebuilt
# from this run's local tarball, unless the bare name is uninstalled too.
# HOMEBREW_DEVELOPER=1 is required for the final pour step: Homebrew
# refuses to install a formula from a bare/relative bottle-tarball path
# (Formulary::FromBottleLoader short-circuits to nil) unless
# HOMEBREW_DEVELOPER or HOMEBREW_TESTS is set — true by default on any
# machine that hasn't opted in, so this sets it explicitly rather than
# relying on the invoking shell's environment.
# `brew trust` (Homebrew's tap-trust gate, tap-trust.md) must be granted
# explicitly right after `tap-new` — a freshly created tap's first
# install is auto-trusted, but a SECOND install of the same tap (as this
# recipe's pour-verification step does, after uninstalling) is not, and
# fails "Refusing to load formula ... from untrusted tap" without this.
bottle: ## Build a Homebrew bottle from the local working tree's HEAD commit, pour it, and run verify-bottle.sh against it (requires brew; not part of 'make check'). See docs/RELEASING.md.
	if ! command -v brew >/dev/null 2>&1; then \
	    echo "FAIL: brew not found on PATH — see https://brew.sh"; \
	    exit 1; \
	fi
	# Never force-remove a bare `xboing` keg this target cannot prove it
	# owns: Homebrew keys the Cellar by the BARE name, and tap-presence is
	# NOT proof of ownership — a crashed prior run can leave the ephemeral
	# tap behind, after which a developer's own public-tap `xboing` would be
	# wrongly force-removed (Cursor + Copilot PR #230). So: always drop the
	# ephemeral tap first (a leftover one also breaks `brew tap-new` below),
	# then REFUSE to proceed if any `xboing` keg is installed and let the
	# developer remove it explicitly. A successful run cleans up its own keg
	# at the end, so normal sequential re-runs start clean.
	brew untap jmf-pobox/xboing-local-bottle 2>/dev/null || true
	if brew list --formula xboing >/dev/null 2>&1; then \
	    echo "FAIL: an 'xboing' formula is installed; 'make bottle' will not remove it" >&2; \
	    echo "  (Homebrew's bare-name keg is shared, so it may be your real install)." >&2; \
	    echo "  Run 'brew uninstall xboing' first, then re-run 'make bottle'." >&2; \
	    exit 1; \
	fi
	rm -f "$(CURDIR)/.tmp/xboing-local-bottle.tar.gz"
	mkdir -p "$(CURDIR)/.tmp"
	git archive --format=tar.gz --prefix=xboing-local-bottle/ \
	    -o "$(CURDIR)/.tmp/xboing-local-bottle.tar.gz" HEAD
	tarball_sha256="$$(shasum -a 256 "$(CURDIR)/.tmp/xboing-local-bottle.tar.gz" | awk '{print $$1}')"; \
	version="$$(bash packaging/game-version.sh)" || exit 1; \
	brew tap-new --no-git jmf-pobox/xboing-local-bottle; \
	brew trust --taps jmf-pobox/xboing-local-bottle; \
	tap_path="$$(brew --repository jmf-pobox/xboing-local-bottle)"; \
	packaging/homebrew/compose-formula.sh \
	    packaging/homebrew/xboing.rb \
	    "file://$(CURDIR)/.tmp/xboing-local-bottle.tar.gz" \
	    "$$tarball_sha256" \
	    "$$tap_path/Formula/xboing.rb" \
	    "$$version"
	brew install --build-bottle jmf-pobox/xboing-local-bottle/xboing
	# Remove any stale bottle artifacts from a prior run BEFORE bottling, so
	# the glob below matches exactly the one this run produces — otherwise a
	# version bump (e.g. 1.0.9 -> 1.0.11) leaves an old `*.bottle.tar.gz`
	# that `ls | tail -1` could pick, or that makes the bare glob expand to
	# multiple paths and break the pour. (Copilot PR #230 review.)
	rm -f ./*.bottle.tar.gz ./*.bottle.json
	brew bottle --no-rebuild jmf-pobox/xboing-local-bottle/xboing
	echo
	echo "Built: $$(ls -1 ./*.bottle.tar.gz 2>/dev/null | tail -1)"
	echo
	echo "Pouring the built bottle to verify it actually runs (not just builds)..."
	brew uninstall jmf-pobox/xboing-local-bottle/xboing
	bottle_file="$$(ls -1 ./*.bottle.tar.gz | tail -1)"; \
	HOMEBREW_DEVELOPER=1 brew install "$$bottle_file"
	poured="$$(brew info --json=v2 jmf-pobox/xboing-local-bottle/xboing | jq -r '.formulae[0].installed[0].poured_from_bottle')"; \
	if [ "$$poured" != "true" ]; then \
	    echo "FAIL: install receipt says poured_from_bottle=$$poured after installing a local bottle tarball" >&2; \
	    exit 1; \
	fi
	version="$$(bash packaging/game-version.sh)" || exit 1; \
	packaging/homebrew/verify-bottle.sh "$$version" xboing
	rm -f "$(CURDIR)/.tmp/xboing-local-bottle.tar.gz"
	# Restore the machine to its prior state — this is a verification target,
	# not an installer. The `*.bottle.tar.gz` left in the repo dir is the
	# deliverable; the poured keg and the ephemeral tap are not, so remove
	# both. Safe here: the start guard only lets us reach this point when the
	# installed `xboing` is our own, so the bare-name uninstall targets it.
	brew uninstall --force xboing 2>/dev/null || true
	brew untap jmf-pobox/xboing-local-bottle 2>/dev/null || true

original-build: ## Build the legacy 1996 Xlib binary in original/ (used for visual-fidelity reference capture).
	$(MAKE) -C original

capture-original: original-build ## Capture visual-fidelity reference PNGs from original/xboing under Xvfb (one-time; commits to tests/golden/original/).
	scripts/capture_original.sh tests/golden/original/

golden-gameplay: ## Regenerate gameplay reference PNGs from the archived X11 game on Linux.
	mkdir -p .tmp
	set -eu; work=$$(mktemp -d "$(CURDIR)/.tmp/gameplay.XXXXXXXX"); \
	trap 'rm -rf -- "$$work"' EXIT; \
	bash scripts/capture_gameplay.sh "$$work"; \
	cmake -S . -B "$$work/build" -DBUILD_TESTING=OFF -DXBOING_REFERENCE_DIR="$$work/original"; \
	cmake --build "$$work/build" --target capture_gameplay; \
	cd "$$work/original"; \
	HOME="$$work" xvfb-run -a -s '-screen 0 1280x1024x24' "$$work/build/capture_gameplay"; \
	out="$(CURDIR)/tests/golden/original/gameplay"; mkdir -p "$$out"; \
	for f in *.ppm; do convert "$$f" -strip "PNG24:$$out/$${f%.ppm}.png"; done

.PHONY: smoke gameplay properties stress replay automation capture-window
capture-window: ## Stream a live X11 window as PNG for the automation runner.
	scripts/visual_capture.sh window "$${XBOING_WINDOW_ID:?Specify a numeric X11 window ID}"

smoke gameplay properties stress: build ## Run an isolated Linux game scenario or generated tests.
	python3 -B scripts/game_automation.py "$(BUILD_DIR)" $@

replay: build ## Replay XBOING_REPLAY, a recorded scenario JSON file.
	python3 -B scripts/game_automation.py "$(BUILD_DIR)" replay "$${XBOING_REPLAY:?Specify a scenario JSON file}"

automation: smoke gameplay properties gameplay-pixels ## Check live launches, saves, generated scenarios and original pixels.

gameplay-pixels: configure ## Compare SDL gameplay under Xvfb against the original pixel captures.
	cmake -S . -B $(BUILD_DIR)
	cmake --build $(BUILD_DIR) --target gameplay-pixels -j$(JOBS)

visual-check-setup: ## Install locked Python dependencies for the optional LLM comparison.
	PATH="$$PATH:$$HOME/.local/bin" UV_PROJECT_ENVIRONMENT=.tmp/venv uv sync --locked --extra visual

visual-check: build bonus-fixtures ## LLM-based visual-fidelity comparison (modern vs. tests/golden/original/). Reads ANTHROPIC_API_KEY from env or `secret-tool lookup service anthropic`. Run `make visual-check-setup` once to install deps.
	@if [ -n "$$DISPLAY" ]; then \
		for screen in presents intro instruct demo keys keysedit preview highscore editor; do \
			if ! [ -d .tmp/visual-check/modern/$$screen ]; then \
				echo "Capturing modern $$screen screenshots..."; \
				BUILD_DIR=$(BUILD_DIR) scripts/visual_capture.sh modern "$$screen:200" .tmp/visual-check/modern/; \
			fi; \
		done; \
		for n in 1 2 3 4; do \
			if ! [ -d .tmp/visual-check/modern/bonus-$$n ]; then \
				echo "Capturing modern bonus scenario $$n screenshots..."; \
				BUILD_DIR=$(BUILD_DIR) BONUS_SCENARIO="$$n" scripts/visual_capture.sh modern "bonus:2400" ".tmp/visual-check/modern/bonus-$$n/"; \
			fi; \
		done; \
	fi
	@echo "Running LLM comparison..."
	.tmp/venv/bin/python scripts/visual_check.py

# --- Visual-capture targets (state-driven screenshot capture) ----------------

golden-screen: original-build ## Capture original goldens for one screen. Usage: make golden-screen SCREEN=intro INTERVAL=200
	scripts/visual_capture.sh original "$(SCREEN):$(or $(INTERVAL),200)" tests/golden/original/

golden-all: original-build ## Capture original goldens for all attract screens (one-time).
	scripts/visual_capture.sh original "all:$(or $(INTERVAL),200)" tests/golden/original/

golden-bonus: original-build ## Capture original goldens for one bonus scenario. Usage: make golden-bonus SCENARIO=1 [INTERVAL=2400]
	BONUS_SCENARIO="$(or $(SCENARIO),1)" scripts/visual_capture.sh original "bonus:$(or $(INTERVAL),2400)" "tests/golden/original/bonus-$(or $(SCENARIO),1)/"

golden-bonus-all: original-build ## Capture original goldens for all 4 bonus scenarios.
	for n in 1 2 3 4; do \
	    BONUS_SCENARIO="$$n" scripts/visual_capture.sh original "bonus:$(or $(INTERVAL),2400)" "tests/golden/original/bonus-$$n/"; \
	done

modern-screen: build ## Capture modern screenshots for one screen. Usage: make modern-screen SCREEN=intro INTERVAL=200
	scripts/visual_capture.sh modern "$(SCREEN):$(or $(INTERVAL),200)" .tmp/visual-check/modern/

bonus-fixtures: build ## Generate savegame v2 fixtures for bonus-screen modern capture (4 scenarios).
	$(BUILD_DIR)/gen_bonus_fixtures tests/fixtures/bonus/

modern-bonus: build bonus-fixtures ## Capture modern bonus screenshots for one scenario. Usage: make modern-bonus SCENARIO=1 [INTERVAL=2400]
	BUILD_DIR=$(BUILD_DIR) BONUS_SCENARIO="$(or $(SCENARIO),1)" scripts/visual_capture.sh modern "bonus:$(or $(INTERVAL),2400)" ".tmp/visual-check/modern/bonus-$(or $(SCENARIO),1)/"

modern-bonus-all: build bonus-fixtures ## Capture modern bonus screenshots for all 4 scenarios.
	for n in 1 2 3 4; do \
	    BUILD_DIR=$(BUILD_DIR) BONUS_SCENARIO="$$n" scripts/visual_capture.sh modern "bonus:$(or $(INTERVAL),2400)" ".tmp/visual-check/modern/bonus-$$n/"; \
	done

dogfood: deb ## Install .deb, launch xboing from .tmp/, verify window opens (requires sudo; skips window check if headless or xwininfo missing).
	mkdir -p .tmp
	rm -f .tmp/xboing_*.deb .tmp/dogfood.deb
	expected="../$$(bash packaging/apt/deb-name.sh)" || exit 1; \
	if [ ! -f "$$expected" ]; then \
	    echo "FAIL: expected package $$expected not found (did make deb succeed?)"; \
	    exit 1; \
	fi; \
	cp "$$expected" .tmp/dogfood.deb; \
	sudo dpkg -i .tmp/dogfood.deb
	( cd .tmp && exec /usr/games/xboing ) & echo $$! > .tmp/dogfood.pid
	sleep 3
	if [ -n "$$DISPLAY" ] || [ -n "$$WAYLAND_DISPLAY" ]; then \
	    if command -v xwininfo >/dev/null 2>&1; then \
	        xwininfo -name "- XBoing II -" > .tmp/dogfood-window.txt 2>&1 || { \
	            echo "FAIL: xboing window not detected"; \
	            kill "$$(cat .tmp/dogfood.pid)" 2>/dev/null || true; \
	            rm -f .tmp/dogfood.pid; \
	            exit 1; \
	        }; \
	        echo "PASS: xboing launched from .tmp/, window detected"; \
	    else \
	        if kill -0 "$$(cat .tmp/dogfood.pid)" 2>/dev/null; then \
	            echo "INFO: display detected but xwininfo unavailable; window check skipped"; \
	            echo "PASS: xboing started from .tmp/ without immediate crash"; \
	        else \
	            echo "FAIL: xboing exited before window-detection grace period"; \
	            rm -f .tmp/dogfood.pid; \
	            exit 1; \
	        fi; \
	    fi; \
	else \
	    if kill -0 "$$(cat .tmp/dogfood.pid)" 2>/dev/null; then \
	        echo "INFO: no display detected ($$DISPLAY/$$WAYLAND_DISPLAY unset); window check skipped"; \
	        echo "PASS: xboing started from .tmp/ without immediate crash"; \
	    else \
	        echo "FAIL: xboing exited before window-detection grace period"; \
	        rm -f .tmp/dogfood.pid; \
	        exit 1; \
	    fi; \
	fi
	kill "$$(cat .tmp/dogfood.pid)" 2>/dev/null || true
	rm -f .tmp/dogfood.pid

# --- Cleanup ---------------------------------------------------------------

clean: ## Remove the debug build dir.
	rm -rf $(BUILD_DIR)

distclean: ## Remove all build artifacts (debug, asan, debian, in-source pollution).
	rm -rf $(BUILD_DIR) $(ASAN_BUILD_DIR) build-install $(COVERAGE_DIR)
	rm -rf $(DPKG_INTERMEDIATES)
	rm -rf CMakeCache.txt CMakeFiles cmake_install.cmake

# --- Quality gates (mirror CI exactly) -------------------------------------

# npx fallback pinned to match docs.yml's DavidAnson/markdownlint-cli2-action
# @05f32210e8... (v19.1.0), which bundles markdownlint-cli2 0.17.2. Bump this
# in lockstep whenever that action pin moves.
lint: ## Lint markdown files (markdownlint-cli2; mirrors docs.yml).
	if command -v markdownlint-cli2 >/dev/null 2>&1; then \
	    markdownlint-cli2; \
	else \
	    npx --yes markdownlint-cli2@0.17.2; \
	fi

format: ## Apply clang-format in-place to src/*.c and include/*.h.
	clang-format -i src/*.c include/*.h

format-check: ## Check formatting without modifying files (mirrors lint.yml clang-format job).
	clang-format --dry-run --Werror src/*.c include/*.h

study-github: ## Compare the frozen PR review extract with GitHub (requires gh and full history).
	set -eu; tmp=$$(mktemp); trap 'rm -f "$$tmp"' EXIT; \
	python3 scripts/study_metrics.py github > "$$tmp"; diff -u docs/study/merges.tsv "$$tmp"

study-check: ## Reconstruct the three study snapshots locally (full history, Linux build tools and cloc).
	set -eu; tmp=$$(mktemp); trap 'rm -f "$$tmp"' EXIT; \
	python3 scripts/study_metrics.py measure > "$$tmp"; diff -u docs/study/measurements.json "$$tmp"; \
	python3 scripts/study_metrics.py table > "$$tmp"; diff -u docs/study/comparison.tex "$$tmp"

docs-gen: ## Regenerate the ADR table and both study data tables (jq and Python 3).
	scripts/gen_adr_table.sh
	scripts/gen_metrics_tex.sh
	set -eu; tmp=$$(mktemp docs/study/comparison.XXXXXXXX); trap 'rm -f "$$tmp"' EXIT; \
	python3 scripts/study_metrics.py table > "$$tmp"; chmod 644 "$$tmp"; mv "$$tmp" docs/study/comparison.tex

docs-pdf: docs-gen ## Regenerate derived tables then compile the three report PDFs (needs jq, pdflatex + bibtex).
	cd docs && pdflatex -interaction=nonstopmode -halt-on-error MODERNIZATION_CASE_STUDY.tex >/dev/null && bibtex MODERNIZATION_CASE_STUDY >/dev/null && pdflatex -interaction=nonstopmode -halt-on-error MODERNIZATION_CASE_STUDY.tex >/dev/null && pdflatex -interaction=nonstopmode -halt-on-error MODERNIZATION_CASE_STUDY.tex >/dev/null
	cd docs && pdflatex -interaction=nonstopmode -halt-on-error ARCHITECTURE_MODERN.tex >/dev/null && pdflatex -interaction=nonstopmode -halt-on-error ARCHITECTURE_MODERN.tex >/dev/null
	cd docs && pdflatex -interaction=nonstopmode -halt-on-error ARCHITECTURE_LEGACY.tex >/dev/null && pdflatex -interaction=nonstopmode -halt-on-error ARCHITECTURE_LEGACY.tex >/dev/null
	cd docs && rm -f *.aux *.log *.out *.toc *.fls *.fdb_latexmk *.bbl *.bcf *.blg *.run.xml
	@echo "Rebuilt docs/*.pdf. Review and commit the .tex, generated tables, and PDFs together."

cppcheck-src: ## Static analysis on src/ (mirrors lint.yml cppcheck (src) step).
	cppcheck \
	  --enable=warning,style,performance,portability \
	  --inline-suppr \
	  --error-exitcode=1 \
	  -I include/ \
	  src/

cppcheck-tests: ## Static analysis on tests/ (mirrors lint.yml cppcheck (tests) step).
	cppcheck \
	  --enable=warning,style,performance,portability \
	  --inline-suppr \
	  --suppress=missingIncludeSystem \
	  --error-exitcode=1 \
	  -I include/ \
	  tests/

cppcheck: cppcheck-src cppcheck-tests ## Run both cppcheck passes.

tidy: build ## Run clang-tidy across src/ (uses build/compile_commands.json).
	# `--extra-arg-before=-Wno-unknown-warning-option` so clang-tidy
	# tolerates GCC-only warning flags (-Wformat-overflow=2,
	# -Wformat-truncation, -Wnull-dereference variants) that CMake
	# wrote into the compile database for the gcc build.  Without
	# this, every translation unit fails on the first unknown flag.
	find src -name '*.c' -exec clang-tidy \
	  --extra-arg-before=-Wno-unknown-warning-option \
	  -p $(BUILD_DIR) {} +

# --- One-shot ---------------------------------------------------------------

audio-literals: ## Print sorted unique sound names passed to sdl2_audio_play() in src/.
	scripts/audio-literals.sh

script-paths: ## Verify developer tools reject paths outside the repository.
	python3 -B tests/test_script_paths.py
	python3 -B tests/test_game_automation.py

audio-literals-check: ## Verify k_known_literals[] in tests matches source call sites.
	scripts/audio-literals-check.sh

formula-coverage: ## Verify runtime dependencies using Homebrew's Ruby interpreter (requires brew).
	brew ruby tests/test_formula.rb

sonar-base: ## Require the PR head to include COVERAGE_BASE (default origin/master).
	@base=$$(git rev-parse --verify --end-of-options "$${COVERAGE_BASE:-origin/master}^{commit}") && \
	git merge-base --is-ancestor "$$base" HEAD || { echo 'Merge the current target branch before analysis.' >&2; exit 1; }

sonar-revision: ## Check that the downloaded or local changed-line report matches HEAD.
	jq -e --arg sha "$$(git rev-parse HEAD)" '.head == $$sha' build/nix/sonar/changed.json

# Compile the reference tool for coverage without linking or running the archived game.
sonar-coverage: COVERAGE_CMAKE_FLAGS = -DXBOING_REFERENCE_DIR="$(CURDIR)/original"
sonar-coverage: COVERAGE_CPPFLAGS = $(XBOING_SONAR_INCLUDES)
sonar-coverage: coverage-test ## Build coverage reports for the maintained SonarQube project.
	if test -f "$(COVERAGE_DIR)/build.ninja"; then \
		cmake --build "$(COVERAGE_DIR)" --target CMakeFiles/capture_gameplay.dir/tools/capture_gameplay.c.o; \
	fi
	python3 -B -m coverage run --branch --source=scripts --data-file=$(COVERAGE_DIR)/.coverage -m unittest discover -s tests -p 'test_*.py'
	gcovr --root . --filter '^(src|include|tools|tests)/' --sonarqube $(COVERAGE_DIR)/sonar-c.xml $(COVERAGE_DIR)
	python3 -m coverage xml --data-file=$(COVERAGE_DIR)/.coverage -o $(COVERAGE_DIR)/sonar-python.xml

changed-coverage: ## Measure C and Python coverage against COVERAGE_BASE (default origin/master).
	bash scripts/changed-coverage.sh
	$(MAKE) sonar-revision

sonar-scope: ## Check the maintained and archived SonarQube scan boundaries offline.
	python3 tests/test_sonar_scope.py

sonar-archive: ## Generate Linux compilation commands for every tracked archived C file.
	mkdir -p build/sonar
	set -eu; tmp=$$(mktemp build/sonar/archive.XXXXXXXX); \
	trap 'rm -f "$$tmp"' EXIT; \
	python3 scripts/sonar_archive.py > "$$tmp"; \
	mv "$$tmp" build/sonar/archive.json

quality: ## Run formatting, static analysis, lint and developer tool checks.
	$(MAKE) sonar-scope
	$(MAKE) format-check
	$(MAKE) cppcheck
	$(MAKE) lint
	$(MAKE) audio-literals-check
	$(MAKE) script-paths

dev-check: quality ## Check source quality, debug tests and sanitizers.
	$(MAKE) test
	$(MAKE) asan-test

nix-check: ## Evaluate all platforms, run sandboxed tests and exercise the development shell.
	nix flake check --no-write-lock-file --no-build --all-systems
	nix flake check --no-write-lock-file -L --cores 4
	nix develop --command uv lock --check --offline
	nix run '.#verify'
	if test "$$(uname -s)" = Linux; then nix run '.#automation'; fi

native-check: dev-check ## Run native checks including Debian packaging, without Nix.
	if command -v brew >/dev/null 2>&1; then \
		HOMEBREW_NO_AUTO_UPDATE=1 $(MAKE) formula-coverage; \
	else \
		echo "Homebrew unavailable: macOS CI will check the formula."; \
	fi
	$(MAKE) deb-lint
	if test "$$(dpkg --print-architecture)" = amd64; then $(MAKE) apt-test lts-check; fi

check: ## Run native and Nix CI checks from the host shell before pushing.
	@test -z "$$XBOING_NIX_SHELL" || { echo 'Use make dev-check here. Run make check outside the XBoing Nix shell.' >&2; exit 1; }
	@command -v nix >/dev/null || { echo 'Full checks require Nix with flakes. Use make native-check for native checks alone.' >&2; exit 1; }
	$(MAKE) native-check
	$(MAKE) nix-check
	echo
	echo "All checks passed."

ci: check ## Alias for 'check'.
