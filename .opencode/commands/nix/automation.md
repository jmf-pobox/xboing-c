---
description: Run the Linux game automation suite
---
On Linux run `nix run .#automation` from the checkout root. Report the live
startup and restore checks, generated scenarios and exact pixel comparisons.
On failure identify the relevant log, screenshot and replay under `build/automation`.
Do not update references.
