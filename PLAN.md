# In-game tools mod (gz-style) for Ocarina of Time 2026

Goal: an exefs code mod that runs inside the game and replaces the Cheat Engine table, the
Python collision viewer and the external TAS player. A text menu drawn over the game, driven by
the controller, with a TCP link to the PC for anything that is easier to do there.

Hard rule, same as gz: the mod must not change game behaviour while it is idle. No game heap
allocations, no shifted addresses, no extra frames or RNG calls. Glitches must work exactly as
on an unmodded game.

## Analysis (version 1.1)

### Executable

Files: `C:\zelda\dd\updates\131072\exefs\` (131072 = update v1.1).

| Module | Contents | Notes |
|---|---|---|
| rtld | dynamic loader | LZ4 segments (flags 0x3f) |
| main | game | ZBIC segments (flags 0xff), text 0x3c461d0, ro 0xc05080, data 0x4f9b80, bss 0x159480 |
| subsdk0 | `movie.nss`: video/audio decoder (movie::MediaDecoder, opus) | LZ4 |
| sdk | Nintendo SDK | LZ4 |

- Program ID `0400486024DEC000` (a Switch 2 style ID; Lichii's mod folder for it already
  exists: `%APPDATA%\eden\load\0400486024DEC000\`).
- `main.npdm`: name `Application`, 64-bit, 39-bit address space, main thread priority 44,
  core 0, stack 0x100000.
- ZBIC is the zstd-based NSO compression added in system version 22.0.0
  (https://github.com/kinnay/zbic, `pip install zbic`). `main` header bytes 0x100.. hold
  `"Owl\0" "ZBIC"` plus parameters. All three segments decompress with `zbic.decompress` and
  match the SHA-256 hashes in the NSO header. Our module does not need ZBIC: a plain NSO
  (uncompressed or LZ4) is accepted by the loader.
- The decompressed text matches the earlier live memory dump (15428 of 15431 pages identical),
  so offsets found with CE carry over.
- The dump is in `scratchpad\main_zbic.bin`; `dynsym.py` there lists imports/exports.

### What main imports (hook points)

| Need | Import | Use |
|---|---|---|
| Controller input | `nn::hid::GetNpadStates` for NpadFullKeyState, NpadHandheldState, NpadJoyDualState, NpadJoyLeftState, NpadJoyRightState | Menu navigation, input blocking while the menu is open, TAS record/playback (frame exact, no window focus needed) |
| Graphics | `nvnBootstrapLoader` | Wrap NVN proc lookup, hook queue present, draw the overlay last |
| Display | `nn::vi` (OpenDefaultDisplay, CreateLayer, GetDisplayVsyncEvent, HDR calls) | Frame timing reference |
| Network | full `nnsocket*` API (Socket, Bind, Listen, Accept, Poll, Recv/Send...) | TCP server for the PC tools |
| Files | `nn::fs` (OpenFile, ReadFile, WriteFile, CreateFile, MountRom, MountSaveData...) | TAS files, settings, reading game data and saves in place |
| Memory | `nn::os::SetMemoryHeapSize`, `AllocateMemoryBlock` | Only to understand the game's heap; the mod must not use them |

Only 65 exports and 1183 imports; game functions are not named, so game hooks use offsets
found from xrefs (as done for PlayerGameParam / shape flags) and are pinned to v1.1.

### Memory layout and the "don't shift anything" rule

- Code modules are mapped in order rtld, main, subsdk0, subsdk9 (ours), sdk. Adding subsdk9
  can move `sdk` but not `main`; game code, data and bss addresses stay the same.
- The game heap lives in its own region (SetMemoryHeapSize), so its addresses do not depend on
  module sizes.
- The mod keeps all of its memory in its own .bss: a fixed pool with a simple allocator, static
  thread stacks, static network buffers. It never calls the game allocator, and never calls game
  functions that allocate unless the user asks for that action (spawn actor, etc.).
- Check for Phase 0: compare the pointer chains used by the CE table (display position
  `[[M+0x4C7E740]]+0x29C`, Link object, PlayerGameParam) and the heap addresses of a few objects
  with and without the mod. They must be identical.

### Frameworks to build on

- exlaunch (https://github.com/shadowninja108/exlaunch): builds the module as `subsdk9`,
  provides inline/replace/trampoline hooks, code patching, nn headers. Build needs devkitA64.
- Starlight (https://github.com/RedBoxing/Starlight) and smo-lunakit
  (https://github.com/Amethyst-szs/smo-lunakit): exlaunch + Dear ImGui over NVN, menus,
  windows. LunaKit has an NVN ImGui backend we can reuse for the overlay.
- smo-practice / the SMO TAS mod: reference for a practice menu and in-game TAS on exlaunch.
- No exlaunch-based TotK mod was found; the engine-specific parts (actors, physics, GameData)
  come from our own reverse engineering.

### Switch 2 hardware

ns2jb (Oct 2026) is a tethered software exploit for firmware 23.0.1 that swaps a program's
ExeFS, so an exefs mod like this one should be loadable there later. Not a goal now; the target
is Lichii. Keep the mod free of emulator-only tricks so it can move to hardware later.

## Setup (done)

- MSYS2 (winget `MSYS2.MSYS2`, `C:\msys64`) with the devkitPro pacman repos `dkp-libs` and
  `dkp-windows`. Keys BC26F752D25B92CE272E0F44F7FD5492264BB9D0 and
  032F4C9D0B8FF3BC84019B7862C7609ADA219C60 are imported and locally signed (the keyring
  package URL returns 403 to curl; pacman itself downloads fine).
- Packages: devkitA64 (GCC 16.1), devkita64-binutils, libnx, switch-tools, general-tools, make,
  python, git.
- `mod/oottools` is exlaunch at upstream commit f9f4b0d (shadowninja108/exlaunch), vendored.
  Changes: `config.mk` (program id, npdm json, `-Wno-error=non-c-typedef-for-linkage` for
  GCC 16), `misc/npdm-json/application.json` title id, `source/program/main.cpp`.
- Build: `C:\msys64\usr\bin\bash.exe -lc 'export DEVKITPRO=/opt/devkitpro; cd <mod/oottools>; make -j8'`
  gives `deploy/subsdk9` (and `deploy/main.npdm`, not installed for now).
- Install: copy `deploy/subsdk9` to `%APPDATA%\eden\load\0400486024DEC000\oottools\exefs\`.
- Logging: `svcOutputDebugString` goes to the Lichii log (`%APPDATA%\eden\log\eden_log.txt`)
  with `log_filter="*:Info Debug.Emulated:Debug"` in qt-config.ini (backup:
  `qt-config.ini.bak-oottools`).

## Status (2026-11-08)

- Phase 0 done: Lichii loads `subsdk9`, hooks run, game plays normally.
- Main base changes every boot (seen 0x8092b000, 0x80eb7000, 0x804dc000, 0x8042f000): always
  work relative to main. Lichii applies built-in patches to main ("Max Resolution",
  "Dynamic FPS"), which are the 3 pages that differ from the file.
- Input: the game calls `GetNpadStates(NpadFullKeyState*, 16, id)` from main+0x3469670
  (function main+0x34693a4) on a 60 Hz poll, independent of the game frame rate (30 fps in
  gameplay, 60 in menus). Layout confirmed: 16 entries of 0x28 bytes, sampling numbers
  consecutive, attributes 3.
- Frames: counted from `nvnQueuePresentTexture` (wrapped through `nvnBootstrapLoader` ->
  `nvnDeviceGetProcAddress`).
- Network: the game initializes nn::socket itself. Lichii's airplane mode must be off
  (`airplane_mode=false`), otherwise every socket() fails with errno 107.
- Phase 1 working: server on TCP 7331 (`mod/client.py`), memory reads match the CE pointer
  chain, TAS playback through the mod moves Link frame by frame with Lichii in the background
  (no window focus, no hotkeys). Requests are served once per frame (~16 per second at the
  current frame rate), so bulk reads should be batched into one request.

### GameData flags (Phase 5, deferred 2026-11-09)

- Names and save format: `D:\zelda save editor\oot-re` (`oot_flags_db.json`, 8554 named; `ootcore.py`).
- In memory there is a full progress.sav image (magic 0x01020304, data offset 0x175d8, same order as the
  file) preceded by a heap block header. It matches the loaded slot exactly but is NOT live: it only
  changes on save.
- Live: an open-addressing map Bool hash -> index (0..11291), 8-byte entries {hash, index}, linear probing,
  slot = hash % capacity, count at map+0x20 (insert code at main+0xdfef94, in the function that also names
  a heap "gmd::GameDataMgr", main+0xdff11c). A plain list of Bool hashes in definition order exists too.
- Not found yet: the live value array the index points into (no byte/u32/bit array within +-4 MB of the
  map matches slot values). Next try: `pattern_search` in client.py (runs inside the game over the whole
  heap) after a fresh load, or trace a getBool call from an AI/event query function
  (e.g. strings `QueryGetGameDataBool`, `SeqQueryGetGameDataBool`).

## Feature list (2026-11-09)

Menu (hold + D-pad Down; hold = L+R by default, ZL+ZR or Minus in Settings):
- Link: position/velocity/state, health, 3 position slots (saved in sd:/oottools/settings.txt), refill health,
  moon jump (hold X), air jump v2 (X in the air starts a new arc), air steering, physics rescan.
- TAS: record to sd:/oottools/tas/recN.txt, play files, stop, retry mode (load position 1 then play) with a
  repeat count.
- Watches: Link info, raw pad, server port, custom watches from sd:/oottools/watches.txt
  (example in mod/watches.example.txt).
- Settings: input HUD strip, combo hold button, reload watches.
- hold+Up pause, hold+Right frame advance. The game never sees hold + D-pad.

Server (mod/client.py): status, read/write/batch, scan, pattern search, link, teleport, physics, health,
TAS load/play/stop/record/play file, pause/step, menu, overlay info, air settings, physics record list.

Untested in game yet: air jump/steering, background physics scan, HUD, repeat count, settings file,
watches, combo choice, teleport velocity reset, actor create probe (main+0x2c2b220, logs 40 calls).

## Added 2026-11-09 (later)

- Actors page: nearest actors (vtable main+0x4B25E18, name at +0x20, pos +0x31C), A teleport to, X delete,
  Y freeze/unfreeze (ports of viewer delete_actor / freeze_actor), R rescan (heap 0x2140000000..0x2160000000).
- Spawner: actor list from sd:/oottools/actors.txt (mod/actors.txt, from ACTORS.csv); A writes the actor name
  into every drop blackboard (viewer drop_slots/set_drop: pots, grass, rocks, chests), break one to spawn it;
  "Restore original drops" puts the old names back.
- Collision page: compound instance records near Link (viewer static_instances: quaternion, translation,
  state 0x20 at +28, 0xFFFF at +30, scale at +32), toggle one (scale 1e-4 / restore), X all within 5 m,
  Y restore all, radar of nearby pieces. Names of pieces are not shown yet (need the loaded tile's owners,
  viewer tile_info / havok.instance_records).
- HUD: pinnable items, controller picture (small/large), corner choice; pause reads the pad itself.
- Ground material under Link: not found yet (no field matched material ids at two spots, one pointer level).
- Actor create API: probes at main+0x2c2b220 (createActorAndConnectSync wrapper, 1 caller) and main+0xf220
  (4 args, 103 callers) log their first calls.

## Phases

### Phase 0: feasibility (first)
1. Toolchain: devkitPro (devkitA64) on Windows, exlaunch checked out under `mod/`.
2. Hello module: `LOAD_KIND := Module`, `PROGRAM_ID := 0400486024DEC000`.
   Hook `nn::hid::GetNpadStates(NpadFullKeyState*)`, log the first call and a frame counter
   with `svcOutputDebugString` (shows in the Lichii log) and to a file.
3. Install to `%APPDATA%\eden\load\0400486024DEC000\tools\exefs\subsdk9` (+ main.npdm if the
   hooks need extra permissions).
4. Confirm: module loads, hook fires every frame, game unchanged (layout check above, plus one
   known glitch done by hand).

### Phase 1: input hook and PC link
- Input: one hook point for all pad styles. Stores the real pad state, can replace it.
  - TAS playback: inject one line per polled frame, same text format as Eden scripts
    (`FRAME KEYS LX;LY RX;RY`) so the existing generator keeps working.
  - TAS record: write the real input per frame.
  - Menu open: game sees neutral input.
- TCP server on a fixed port (own thread, static stack, `nnsocket` API). Simple commands:
  read/write memory, read Link state, teleport, load and start a TAS file, frame advance, pause.
- Python client in `viewer/` replaces `cemem.py` / the CE pipe.

### Phase 2: overlay menu
- Hook NVN through `nvnBootstrapLoader`, draw after the game's frame is done, before present.
- First version: bitmap font text menu (like the gz screenshot). ImGui later if useful.
- Open with a button combo (L+R+D-pad down, configurable). Navigation with D-pad/A/B.
- Pages: Warps, Cheats, Link (pos/vel/state), Watches, TAS, Collision, Flags, Settings.

### Phase 3: port the CE table
- Watches: position, velocity, air/ground state bits (linkobj+0x4AA), HP.
- Teleport by calling the game's own set-position path, not raw writes (no stick nudge needed).
- Moonjump, speed, health refill, InvalidFallTime / void watchdog display.

### Phase 4: TAS inside the mod
- Record, save, load, play from the menu; frame advance and pause; savestate-free resets by
  teleport + restoring Link state.

### Phase 5: game data
- GameData flags (read/write through the game's own API), inventory, save file fields.
- Actor spawn by calling the game's create function (find via xrefs from ACTORS.csv names).
- Read romfs files in place through the game's resource system (no extraction).

### Phase 6: collision tools
- Use the game's own physics raycast: aim, show material and shape flags of the surface hit.
- Toggle/disable a body, move it, highlight nearby triangles (reusing viewer logic).

## Open questions
- Which NVN calls this build uses for present (check via the bootstrap loader at runtime).
- Whether Lichii honours npdm changes from a mod folder (only needed if hooks need extra
  syscalls; exlaunch normally works with the stock npdm in emulators).
- Exact controller hook: hid directly, or the game's own controller manager above it (better for
  TAS determinism if the game polls hid more than once per frame).
