{
  description = "XBoing development and native tests";
  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { nixpkgs, ... }:
    let
      systems = [ "x86_64-linux" "aarch64-linux" "aarch64-darwin" ];
      perSystem = system:
        let
          pkgs = nixpkgs.legacyPackages.${system};
          inherit (pkgs) lib;
          linux = pkgs.stdenv.hostPlatform.isLinux;
          # LLVM 21's ASan can deadlock before main on macOS 26.4+.
          # LLVM 22.1.8 includes the dyld fix (llvm/llvm-project#188913).
          llvm = pkgs.llvmPackages_22;
          stdenv = if linux then pkgs.gcc16Stdenv else
            assert lib.assertMsg
              (lib.versionAtLeast llvm.stdenv.cc.version "22.1.8" &&
               lib.versionAtLeast llvm.compiler-rt.version "22.1.8")
              "XBoing on macOS requires Clang and compiler-rt >= 22.1.8 for ASan startup";
            llvm.stdenv;
          python = pkgs.python3.withPackages (ps: [ ps.pyyaml ps.coverage ] ++ lib.optional linux ps.hypothesis);
          nativeBuildInputs = with pkgs; [ cmake ninja pkg-config gnumake ];
          # SDL2_image and SDL2_mixer use private pkg-config dependencies.
          buildInputs = with pkgs; [
            SDL2 SDL2_image SDL2_mixer SDL2_ttf cmocka libtiff libwebp libsndfile
          ] ++ lib.optionals linux [ libpulseaudio alsa-lib libjack2 ];
          tools = with pkgs; [
            git llvm.clang-tools cppcheck python uv jq shellcheck
            markdownlint-cli2 coreutils gnugrep gnused gawk perl
          ] ++ lib.optionals linux [
            gdb gcovr lcov xvfb-run xorg-server xauth xdotool xwininfo xprop
            imagemagick binutils python3Packages.diff-cover
          ];
          commands = {
            build = "build";
            test = "test";
            sanitize = "asan-test";
            quality = "quality";
            verify = "dev-check";
          } // lib.optionalAttrs linux {
            visual = "gameplay-pixels";
            coverage = "coverage";
            smoke = "smoke";
            gameplay = "gameplay";
            properties = "properties";
            stress = "stress";
            automation = "automation";
          };
          app = name: target: {
            type = "app";
            meta.description = "XBoing: ${name}";
            program = "${pkgs.writeShellScript "xboing-${name}" ''
              set -eu
              cd "$(git rev-parse --show-toplevel)"
              # A parent make check can pass host BUILD_DIR and compiler
              # assignments to recursive makes through MAKEFLAGS.
              unset MAKEFLAGS MFLAGS MAKEOVERRIDES GNUMAKEFLAGS
              exec nix develop . --command ${target} "$@"
            ''}";
          };
        in {
          devShells.default = (pkgs.mkShell.override { inherit stdenv; }) {
            inherit buildInputs;
            nativeBuildInputs = nativeBuildInputs ++ tools;
            CMAKE_GENERATOR = "Ninja";
            XBOING_NIX_SHELL = "1";
            BUILD_DIR = "build/nix/debug";
            ASAN_BUILD_DIR = "build/nix/asan";
            COVERAGE_DIR = "build/nix/coverage";
            JOBS = "4";
            UV_PYTHON = "${python}/bin/python3";
            UV_PYTHON_DOWNLOADS = "never";
            shellHook = ''
              unset CPATH C_INCLUDE_PATH CPLUS_INCLUDE_PATH LIBRARY_PATH PYTHONPATH LD_LIBRARY_PATH
              unset CMAKE_TOOLCHAIN_FILE PKG_CONFIG_LIBDIR
              # Prefer pinned SDL configs even when Homebrew exports its prefix.
              export CMAKE_PREFIX_PATH="${lib.makeSearchPathOutput "dev" "" buildInputs}"
              export CC=${stdenv.cc}/bin/cc
              export CLANGD_FLAGS="--compile-commands-dir=$(git rev-parse --show-toplevel)/$BUILD_DIR"
            '' + (if linux then ''
              # The sanitizer intercepts sdl2-compat's dlopen of SDL3.
              export XBOING_SDL3_LIB=${lib.getLib pkgs.sdl3}/lib
              # CMake cannot record the Nix compiler wrapper's implicit includes.
              export XBOING_SONAR_INCLUDES="${lib.concatMapStringsSep " "
                (pkg: "-isystem ${lib.getDev pkg}/include")
                (with pkgs; [ SDL2 SDL2_image SDL2_mixer SDL2_ttf cmocka libx11 xorgproto ])}"
              # Nix's fortified libc headers require optimization.
              export COVERAGE_OPT=-Og
            '' else ''
              # Match sdl2-compat's private SDL3 build for intercepted dlopen calls.
              export XBOING_DYLD_SDL3_LIB=${lib.getLib (pkgs.sdl3.override { traySupport = false; })}/lib
            '');
          };
          apps = lib.mapAttrs (name: target: app name "make ${target}") commands // {
            play = app "play" ''bash -ec 'make build; exec "$BUILD_DIR/xboing" "$@"' xboing'';
          } // lib.optionalAttrs linux {
            replay = app "replay" ''bash -ec '
              if (( $# != 1 )); then echo "Usage: nix run .#replay -- scenario.json" >&2; exit 2; fi
              export XBOING_REPLAY="$1"
              exec make replay
            ' xboing'';
            changed-coverage = app "changed-coverage" ''bash -ec '
              if (( $# > 1 )); then echo "Usage: nix run .#changed-coverage -- [base-ref]" >&2; exit 2; fi
              export COVERAGE_BASE="''${1:-origin/master}"
              exec make changed-coverage
            ' xboing'';
          };
          checks.native = stdenv.mkDerivation {
            name = "xboing-native-tests";
            src = lib.fileset.toSource {
              root = ./.;
              fileset = lib.fileset.unions [
                ./CMakeLists.txt ./include ./src ./tests ./tools ./assets ./sounds ./levels
                ./packaging ./original/docs/problems.doc ./xboing.man.in
              ];
            };
            nativeBuildInputs = nativeBuildInputs ++ [ pkgs.python3 ];
            inherit buildInputs;
            cmakeBuildType = "Debug";
            doCheck = true;
            checkPhase = ''
              export HOME="$TMPDIR/home"
              mkdir -p "$HOME"
              ctest --no-tests=error --output-on-failure --output-junit test.xml
            '';
            installPhase = ''
              mkdir -p "$out"
              cp test.xml "$out/"
            '';
          };
        };
    in nixpkgs.lib.genAttrs [ "devShells" "apps" "checks" ]
      (output: nixpkgs.lib.genAttrs systems (system: (perSystem system).${output}));
}
