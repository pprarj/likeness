# Third-party headers

`commonlibsse-ng/` is a git submodule (`alandtse/CommonLibVR`, branch `ng`,
pinned to **v6.7.1**). Run `git submodule update --init plugin-skse/extern/commonlibsse-ng`.

`MagelightUI/` is committed, with its licence (MIT) and its own `ORIGEM.md`:
the header of Magelight UI v1.9.0, the second UI backend.

`prismaui-api/` is committed, **unmodified**, with the Prisma UI License
(`LICENSE.md`) beside it and its own `ORIGEM.md` (repository, tag, commit,
hash). That licence lets an unmodified copy be shared with the licence
included; it forbids public distribution of a modified one and restricts
commercial use (D069, which closes what D065 left open).

One more header is needed to compile and is **not committed**: this project did
not write it. Its folder is listed in `.gitignore`; copy the file in yourself.

| Folder | File | Where to get it |
|---|---|---|
| `skee-modderresource/` | `IPluginInterface.h` | the `ModderResource` folder of the RaceMenu install. The upstream file forward-declares game types at global scope; the copy used here only adds an alias block (`namespace SKEE { using RE::TESObjectREFR; ... }`) before the first interface, so it type-checks against CommonLibSSE-NG. Nothing past that block is edited. |

Do not edit any of the headers past what is described above.
