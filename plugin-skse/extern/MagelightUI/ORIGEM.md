# MagelightUI - origin and how to re-vendor

One third-party header. **Not authored by this project.** The licence ships
with it: `LICENSE.txt`, next to this file.

## Where it came from

| | |
|---|---|
| File | `MagelightUI_API.h`, the C++ API header of Magelight UI |
| Copied from | `api/MagelightUI_API.h` of `github.com/Severause/MagelightUI`, tag `v1.9.0` (commit `b945c71f27e6d9a18466dd6bb695103dcf58fd8d`) - the tag of the Magelight UI host this project is built and tested against (host 1.9.0) |
| Copied on | 2026-11-21 |
| Hash | sha256, first 16 hex: `af6bc4a065fb7632` as downloaded (75270 bytes, LF); `dd94bcd1f51dec5b` as stored here (74364 bytes) |
| Licence | MIT, "Copyright (c) 2026 Severause" - the `LICENSE` of the same tag, saved as `LICENSE.txt` (sha256 first 16 hex `1d3bc073f6ccb5f7`, unchanged) |

## The one change

The project keeps every source file ASCII-only. The upstream header carries
three non-ASCII characters in its comments, and nothing else differs between
the download and the stored file: U+2014 (em dash, 54 times) and U+2500 (box
drawing, 397 times) became `-`, U+2192 (arrow, 4 times) became `->`. No code
line changed. To check: apply that replacement to a fresh download and compare
the hash above.

The installed mod ships no header, so the framework's repository is the copy
of record. Magelight UI itself is **not redistributed**: this project ships only
its own DLL, and the panel's page in the folder Magelight serves.

## What is not here

`api/MagelightUI_Mod.h`, a convenience wrapper in the same repository, is not
copied: nothing from it is in this project.

## Re-vendoring

Download `api/MagelightUI_API.h` and `LICENSE` from the framework tag that
matches the installed Magelight UI, apply the replacement above, compare, and
update the table. Every name `src/Panel/MagelightBackend.cpp` calls must still
exist in the new header, with the same signature (`RequestApi4`, `RegisterMod`,
`UnregisterMod`, `CreateViewEx`, `ShowView`, `RegisterJSListenerEx`,
`InteropCall`, `RequestUIMode`, `ReleaseUIMode`, `CancelUIModeRequest`,
`GetUIModeOwner`, `IsUIModeActive`, `SetEscapeCapture`, `PostGameTask`,
`GetLastErrorMessage`).
