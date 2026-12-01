# Building Likeness

This repository holds source only. Building produces the files a release archive
carries; it does not produce an installed mod on its own.

## The SKSE plugin (C++)

`plugin-skse/` builds `Likeness.dll`, which goes to `Data/SKSE/Plugins/`.

| | |
|---|---|
| Compiler | MSVC, C++23. Visual Studio 2022 with the "Desktop development with C++" workload |
| CMake | 3.21 or newer |
| vcpkg | manifest mode; `VCPKG_ROOT` must point at your clone (set it after running `VsDevCmd.bat`, which overrides it) |
| Submodule | `plugin-skse/extern/commonlibsse-ng` - CommonLibSSE-NG (`alandtse/CommonLibVR`, branch `ng`), pinned to **v6.7.1** |
| Headers | `PrismaUI_API.h` and `MagelightUI_API.h` are committed unmodified with their licences; `IPluginInterface.h` is copied in by hand: see `plugin-skse/extern/ORIGEM.md` |

```
git submodule update --init plugin-skse/extern/commonlibsse-ng
cmake --preset vs2022-windows -S plugin-skse
cmake --build plugin-skse/build --config Release
```

Always build `Release`: a `Debug` build links the debug CRT, which players do not
have, and SKSE then refuses to load the DLL (error `0000007E`).

After a successful build CMake copies the DLL to `../../SKSE/Plugins/` (two levels
above `plugin-skse/`). Override with `-DLIKENESS_OUTPUT_FOLDER=<path>`, or pass an
empty string to skip the copy.

## Unit tests

Pure-logic suites that never touch the game (`jslot_tests`, `resolver_tests`,
`keep_current_tests`, `parser_tests`, `random_spec_tests`, `iteration_tests`,
`keyname_tests`, `trifilter_tests`, `settled_read_tests`, `cancelable_delay_tests`,
`hotkey_gate_tests`, `panel_focus_tests`, `bench_keys_tests`, `tint_offsets_tests`,
`api_tests`, `preset_lifetime_tests`, `packs_tests`). They
resolve `tests/fixtures` relative to the working directory, so run them from
`plugin-skse/`:

```
cd plugin-skse
build\Release\jslot_tests.exe
```

Some fixtures are not redistributed here: the `.jslot` presets and the two RaceMenu
`.ini` files in `plugin-skse/tests/fixtures/` come from third-party mods or have no
recorded origin, so they are ignored by git. Put your own RaceMenu-produced `.jslot`
files (at least two) there to run the round-trip check; the RaceMenu inis are
`sliders/human.ini` and `races.ini` from `RaceMenu.bsa`, saved as `racemenu_human.ini`
and `racemenu_races.ini`. Without them the affected checks print `SKIP` and the
rest of the suite still runs.

## The panel

`panel/index.html` is the view. The same file is copied to
`Data/PrismaUI/views/Likeness/` (Prisma UI) and to `Data/Magelight/Likeness/views/`
(Magelight UI) in the installed mod; with `backend = auto` the plugin uses the first
framework that answers. The default configuration in `config/` goes to
`Data/SKSE/Plugins/`, and the descriptor packs in `data/packs/` go to
`Data/SKSE/Plugins/Likeness/packs/`: without them the descriptors stay unresolved, and
without `hair-length.json` a hair length word falls back to the hairstyle's name.
