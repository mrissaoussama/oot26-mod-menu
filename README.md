# oot26-mod-menu

In-game mod menu for The Legend of Zelda: Ocarina of Time (Switch 2), built on
[exlaunch](https://github.com/shadowninja108/exlaunch), plus the Python client and tools that talk to it.

It is the companion of [oot26-tools](https://github.com/mrissaoussama/oot26-tools) (Cheat Engine table and
collision viewer). Clone this repo as the `mod` folder inside oot26-tools: the viewer loads `mod/client.py`
for the void map and ground test.

## Layout
| Path | What |
|---|---|
| `oottools/` | exlaunch module (C++ source, `config.mk`, `Makefile`) |
| `client.py` | Python client for the mod's server (used by the viewer) |
| `tools/` | Hotkeys, terrain/geometry/travel generators, NSO helpers |
| `PLAN.md` | Notes and roadmap |

`terrain/` and `geom.bin` are generated from your own romfs dump and are not in the repo.
Copy `watches.example.txt` and `tools/hotkeys.json` locally as needed.

## Build
Needs devkitPro with devkitA64 (MSYS2 on Windows).

```sh
cd oottools
./exlaunch.sh build
```

Output: `oottools/deploy/subsdk9` and `oottools/deploy/main.npdm`.
Target program ID: `0400486024dec000` (see `oottools/config.mk`).

### Switch 2 rtld
The Switch 2 rtld (newer Lichii builds) only takes the classic module path when the module's first word is
0, 0xEA000000 or 0x14000002. Stock exlaunch starts with 0x14000008 (b +0x20) and crashes.
`oottools/source/lib/init/crt0.s` starts with `b +8` and puts `b entrypoint` in word 2, so builds work
on Switch 2 as is. `tools/fix_exlaunch_head.py in out` does the same patch on an already built subsdk.

## Install
Copy `subsdk9` and `main.npdm` to the game's exefs mod folder for your emulator
(for example `<mods>/0400486024dec000/oottools/exefs/`). Prebuilt files are on the Releases page.
