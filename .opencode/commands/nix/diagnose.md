---
description: Check a C file with the Nix compilation database
---
From the checkout root run `nix run .#build` if `build/nix/debug/compile_commands.json` is missing.
Run `nix develop -c clangd --compile-commands-dir=build/nix/debug --check=src/config_io.c`.
If a file was requested, substitute only a validated repository C file under `src` or `tests` as a single quoted argument.
Confirm database loading and report diagnostics.
