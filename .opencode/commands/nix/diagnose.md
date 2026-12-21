---
description: Check a C file with the Nix compilation database
---
From the checkout root, list eligible paths with `git ls-files -- 'src/*.c' 'tests/*.c'`.
Default to `src/config_io.c`. Accept only one exact entry matching `^(src|tests)/[A-Za-z0-9_]+\.c$`.
Reject symlinks, missing files and any other input. Never put raw user input in a shell command.
Run `nix run .#build` if `build/nix/debug/compile_commands.json` is missing.
Run `nix develop -c clangd --compile-commands-dir=build/nix/debug '--check=src/config_io.c'`,
replacing the example path only with the selected entry from Git's output.
Confirm database loading and report diagnostics.
