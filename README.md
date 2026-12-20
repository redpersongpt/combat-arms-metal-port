# Combat Arms Metal Port

Work toward running the Combat Arms PC client natively on Apple Silicon Macs, with Metal
instead of Direct3D 9 and without Wine, Rosetta or CrossOver.

This is an unofficial fan project. It has no connection to Nexon, VALOFE or anyone else who
owns or has owned Combat Arms. "Combat Arms" is their trademark, and every game file, model,
texture, sound, logo and line of the original game code belongs to them. None of that is in
this repository.

## Status

On the developer's machine (M2 Pro, macOS 27) the native client logs in to the bundled local
lobby, opens the shop and inventory, and plays single player matches with bots: Fireteam,
One Man Army and TAG. Online play against other people is not a goal.

Read this before you clone anything: **this repository does not build a playable client by
itself.** The client is made by compiling the original LithTech Jupiter EX / Combat Arms C++
sources with a few hundred patches on top. Those sources are not ours to publish. The patches
are not published either, because a unified diff of a file carries large parts of that file
with it. Some files of the macOS platform layer were adapted line by line from the Windows
originals, and they are held back for the same reason (see "What is not here").

The parts below are our own code and do work on their own.

## What is here

| Path | What it is | Builds alone |
|---|---|---|
| `native/d3d9metal` | The subset of Direct3D 9 the LithTech renderer uses, implemented on Metal: fixed function pipeline turned into generated MSL, DXT textures, render targets, state blocks, a D3DX subset, effect files ported by hand to MSL | yes |
| `native/compat` | Win32 and MSVC CRT compatibility layer: types, threads, events, INI files, a 16-bit `wchar_t` CRT (`wcrt16`), MSVC `printf` semantics, ATL/CString shims | yes, as a library |
| `native/sound` | A mixer behind the Miles Sound System `AIL_*` API the engine calls, on CoreAudio | with the engine |
| `native/engine` | macOS platform code for the engine: Cocoa window and input, DirectInput 8 on top of Cocoa events, GDI text on CoreText, data paths, the test drivers (`host_autotest`, headless and windowed engine tests) | no |
| `native/game` | Game side additions: bot navigation and parkour for One Man Army and TAG, compatibility headers, test probes | no |
| `native/viewer` | `caviewer`, a Metal viewer for `.LTB` models (with skeletal animation) and `.DTX` textures | needs the Twofish code, see below |
| `native/mk`, `native/Makefile` | The build: stages the original sources (CP949 to UTF-8, CRLF to LF), applies patches, builds every module as arm64 | no |
| `native/tests` | Unit tests for the compat layer and an end to end suite that drives the real client offscreen | partly |
| `native/package` | Builds `CombatArms.app` and a DMG from a finished build | no |
| `MacPort/cae-lobby` | A local auth and lobby server for single player: account, shop, inventory, gift boxes, room flow. A macOS port of the CAE emulator, extended a lot | builds, but needs shop data to run |
| `MacPort/tools/ltb` | `.LTB` to glTF (`.glb`) converter for Blender, pure Python | yes |
| `MacPort/tools/rez.py` | Lists and extracts `.REZ` archives | yes |
| `MacPort/tools/bak2json` | Reads SQL Server 2022 `.bak` files directly and exports tables as JSON, no SQL Server needed | yes |
| `MacPort/tools/*` | Older tools from the Wine based version: Rosetta WoW64 patcher, config localizer, profile helpers | yes |
| `windows/` | Packaging experiment for a Windows build of the launcher and lobby | no |

Most of the internal notes (`NATIVE_PORT.md`, `native/README.md`, `native/PLAN_*.md`, the READMEs
in the subfolders) are in Turkish, because that is the language the project was worked in.

## What is not here

- Any Combat Arms client or server file: `.REZ`, `.LTB`, `.DTX`, sounds, movies, configs,
  executables, DLLs, the Miles and Bink binaries.
- The original engine and game sources, and our patches to them (`native/patches/`).
- Platform layer files adapted from the original Windows code:
  `native/engine/sys/mac/{de_file.cpp, dsys_interface.cpp, ifaces_mac.cpp, lthread.cpp,
  lthread.h, ltlibraryloader.cpp, winsync.h, wsinterface_mac.cpp}` and
  `native/engine/sys/mac/app/{client_app.cpp, dinput_mac.h, host_cmdline.cpp}`.
- The game's encryption keys. Tools that decrypt attribute files read them from the
  `CA_TWOFISH_KEY` and `CA_TWOFISH_IV` environment variables.
- The Twofish and Blowfish implementations that came with the game
  (`MacPort/tools/cafish/cryptmgr_twofish_impl.{c,h}`, `MacPort/tools/profilecrypt/blowfish.cpp`).
- The lobby's shop and item data (`MacPort/cae-lobby/data/`). It is game data.
- Screenshots and renders of the game.

## Requirements

- A Mac with Apple Silicon (arm64). Intel Macs are not supported.
- macOS 13 or newer. Development happened on macOS 27.
- Xcode Command Line Tools (`xcode-select --install`). Apple clang, GNU make 3.81, `iconv`
  and `patch` come with macOS. Nothing from Homebrew is needed.
- Python 3.9 or newer for the tools.

## Bringing your own game files

You need your own copy of the Windows client. The port was developed against the Brazilian
client, version 1709.01. Other regions and versions were not tested and will probably not
match.

1. Copy the whole client folder (the one with `Engine.exe` and the `Game` folder full of
   `.REZ` files) to `MacPort/Client/` in your clone, so that you end up with
   `MacPort/Client/Game/*.REZ`.
2. Keep that copy out of git. `.gitignore` already ignores `MacPort/Client/`, `*.rez`,
   `*.ltb` and `*.dtx`.
3. Tests write into the data folder, so `native/mk/test_data.sh` makes an APFS clone of it
   first. Your original copy is not touched.

## Building what builds

The lobby server:

```sh
cd MacPort/cae-lobby
make
./cae-lobby --help
```

It will not start without the shop tables (`master/*.json` under `--data DIR`), and `make test`
needs them too. That data comes from the game's own database and is not shipped here.
`MacPort/tools/bak2json` is the exporter we used to produce it.

The Metal layer:

```sh
cd native/d3d9metal
make
D3D9M_GAME_DIR=/path/to/extracted/Game make test
```

All 220 checks pass with game data. Without it, 30 of them fail, because they load the game's
real shader and texture files.

The model converter:

```sh
cd MacPort/tools/ltb
python3 ltb2gltf.py /path/to/Game/MODELS/SomeModel.ltb out.glb
python3 ltb2gltf.py --help
```

The viewer needs a Twofish implementation with the `twofish_*` names in
`MacPort/tools/cafish/` (the reference code by Doug Whiting et al. with those names), plus the
two key variables above.

## The full client

`native/mk/config.mk` expects the original sources at
`Source/src/CombatArms_UC/CombatArms` and the patches at `native/patches/`. With both in
place:

```sh
cd native
make -j8
make ENGINE_RENDERER=d3d client
sh package/build_app.sh
```

This repository does not provide either of them, and does not tell you where to find them.

## Credits

- `MacPort/cae-lobby` started as a port of the CAE emulator by Andrey Zhukov
  (MIT No Attribution). See `NOTICE`.
- Twofish was designed by Bruce Schneier, John Kelsey, Doug Whiting, David Wagner, Chris Hall
  and Niels Ferguson.

## License

MIT for the code in this repository, see `LICENSE`. That covers our code only. It gives you no
rights to Combat Arms itself or to any of its files.
