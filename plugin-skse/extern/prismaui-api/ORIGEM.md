# prismaui-api - origin and how to re-vendor

One third-party header. **Not authored by this project, and not edited by it.**
The licence ships with it: `LICENSE.md`, next to this file.

## Where it came from

| | |
|---|---|
| File | `PrismaUI_API.h`, the C++ API header of Prisma UI |
| Copied from | `src/PrismaUI_API.h` of `github.com/PrismaUI-SKSE/framework`, tag `1.5.1` (commit `aaef071`) |
| Same bytes as | the copy the Lifecast project (same author) vendors, `extern/PrismaUI/PrismaUI_API.h` |
| Copied on | 2026-11-21 |
| Hash | sha256, first 16 hex: `c359a4b0b20da6de` (5992 bytes, UTF-8 with BOM) |
| Licence | Prisma UI License (`LICENSE.md`, same tag; sha256 first 16 hex `d0c465225b74ce3f` with line endings as LF, which is how this repository stores `.md`) |

The licence allows the Original Version to be shared unmodified as long as the
licence travels with it, unmodified - which is why both files are here, and why
neither may be edited. The BOM on the first line of the header is part of the
original and stays. Prisma UI itself is **not redistributed**: this project
ships only its own DLL.

An earlier copy of this header in the working tree had been reformatted and had
its `L"PrismaUI.dll"` literal turned into a narrow one. That is a modified
version; it was replaced by the original above (D069).

## Not edited, and how it compiles anyway

The header calls `GetModuleHandle(L"PrismaUI.dll")`, which only compiles with
`UNICODE` defined. This project builds without it. The one file that includes
the header, `src/Panel/PrismaBackend.cpp`, maps `GetModuleHandle` to
`GetModuleHandleW` right before the include and undoes the mapping after it.

## Re-vendoring

Download `src/PrismaUI_API.h` and `LICENSE.md` from the framework tag that
matches the installed Prisma UI, compare, and update the table.
