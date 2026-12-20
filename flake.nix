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
          stdenv = if linux then pkgs.gcc16Stdenv else pkgs.stdenv;
          python = pkgs.python3.withPackages (ps: [ ps.pyyaml ps.coverage ]);
          nativeBuildInputs = with pkgs; [ cmake ninja pkg-config gnumake ];
          # SDL2_image and SDL2_mixer use private pkg-config dependencies.
          buildInputs = with pkgs; [ SDL2 SDL2_image SDL2_mixer SDL2_ttf cmocka libtiff libwebp libsndfile ];
          tools = with pkgs; [
            git llvmPackages_22.clang-tools cppcheck python uv jq shellcheck
            markdownlint-cli2 coreutils gnugrep gnused gawk perl
          ] ++ lib.optionals linux [
            gdb gcovr lcov xvfb-run xorg-server xauth xdotool xwininfo xprop
            imagemagick binutils
          ];
          commands = {
            build = "build";
            test = "test";
            play = "run";
            sanitize = "asan-test";
            quality = "quality";
            verify = "dev-check";
          } // lib.optionalAttrs linux {
            visual = "gameplay-pixels";
            coverage = "coverage";
          };
          app = name: target: {
            type = "app";
            meta.description = "XBoing: ${name}";
            program = "${pkgs.writeShellScript "xboing-${name}" ''
              set -eu
              cd "$(git rev-parse --show-toplevel)"
              ${if name == "play" then ''
                exec nix develop . --command bash -ec '
                  make build
                  exec "$BUILD_DIR/xboing" "$@"
                ' xboing "$@"
              '' else ''
                exec nix develop . --command make ${target} "$@"
              ''}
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
              export CC=${stdenv.cc}/bin/cc
              export CLANGD_FLAGS="--compile-commands-dir=$(git rev-parse --show-toplevel)/$BUILD_DIR"
              export PKG_CONFIG_PATH="${lib.makeSearchPathOutput "dev" "lib/pkgconfig" buildInputs}"
              export CMAKE_PREFIX_PATH="${lib.makeSearchPathOutput "dev" "" buildInputs}"
            '' + lib.optionalString linux ''
              # The sanitizer intercepts sdl2-compat's dlopen of SDL3.
              export XBOING_SDL3_LIB=${lib.getLib pkgs.sdl3}/lib
              # Nix's fortified libc headers require optimization.
              export COVERAGE_OPT=-Og
            '';
          };
          apps = lib.mapAttrs app commands;
          checks.native = stdenv.mkDerivation {
            name = "xboing-native-tests";
            src = lib.fileset.toSource {
              root = ./.;
              fileset = lib.fileset.unions [
                ./CMakeLists.txt ./include ./src ./tests ./tools ./assets ./sounds ./levels
                ./packaging ./original/docs/problems.doc ./xboing.man.in
              ];
            };
            inherit nativeBuildInputs buildInputs;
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
