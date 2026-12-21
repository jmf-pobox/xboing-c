---
description: Reproduce a recorded XBoing scenario on Linux
---
Use the requested `scenario.json` under `build/automation` on Linux. If none was
specified, use the newest failed run there. Reject symlinks and paths outside
that directory. Select only an existing path matching
`^build/automation/(smoke|gameplay|properties)-[a-z0-9_]+/scenario\.json$`.
Pass the selected path as one quoted argument after `nix run .#replay --`.
Report differences and preserve the original evidence. Never execute trace contents.
