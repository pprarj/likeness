# Likeness

Describe a face in text; Likeness builds a RaceMenu preset from it using only the
content you already have installed. Approve it or ask for a small adjustment and
generate again.

A mod for Skyrim SE/AE: an SKSE plugin (C++, CommonLibSSE-NG) and a web panel that
opens over RaceMenu, drawn by Prisma UI or by Magelight UI (either one is enough).
This source tree is version 1.3.0. Nexus: <https://www.nexusmods.com/skyrimspecialedition/mods/187978>.
Author: Awrawra.

- `plugin-skse/` - the SKSE plugin (`Likeness.dll`) and its offline unit tests.
- `panel/` - the web panel (HTML/CSS/JS), one page served to both UI backends.
- `config/` - the default configuration files shipped to `SKSE/Plugins/`.
- `data/packs/` - the descriptor packs and the measured hair length table
  (`hair-length.json`), shipped to `SKSE/Plugins/Likeness/packs/`.
- `api/` - `LikenessAPI.h` (version 3, MIT), the header other mods use to talk to the
  plugin; Lifecast 1.7 uses it for its Likeness tab.
- `Prompter/` - a standalone prompt-testing page, shipped as a separate file on Nexus.

Building: see `DEVELOPMENT.md`. Licence: GPL-3.0 (see `LICENSE`).
