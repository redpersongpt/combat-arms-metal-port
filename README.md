<p align="center">
  <img src="docs/banner/banner.png" alt="Combat Arms Metal Port" width="100%">
</p>

<p align="center">
  <a href="#quick-start">Quick start</a> &nbsp;·&nbsp;
  <a href="#using-the-metal-layer-in-your-build">Using the Metal layer</a> &nbsp;·&nbsp;
  <a href="#whats-here">What's here</a> &nbsp;·&nbsp;
  <a href="#whats-not-here">What's not here</a> &nbsp;·&nbsp;
  <a href="#license">License</a>
</p>

Work toward running the Combat Arms PC client natively on Apple Silicon Macs, with Metal
instead of Direct3D 9 and without Wine, Rosetta or CrossOver.

The most reusable part is `native/d3d9metal`: the subset of Direct3D 9 that the LithTech
Jupiter EX renderer uses, implemented on Metal. If you already have the game's source tree,
you can hook this repository up to it in one command and build the renderer against Metal.

This is an unofficial fan project. It has no connection to Nexon, VALOFE or anyone else who
owns or has owned Combat Arms. "Combat Arms" is their trademark, and every game file, model,
texture, sound, logo and line of the original game code belongs to them. None of that is in
this repository, and it does not tell you where to get any of it.

## Status

On the developer's machine (M2 Pro, macOS 27) the native client logs in to the bundled local
lobby, opens the shop and inventory, and plays single player matches with bots: Fireteam,
One Man Army and TAG. Online play against other people is not a goal.

This repository alone does not build that client. The client is the original C++ sources
compiled with a few hundred patches on top, and neither the sources nor the patches are
published here (a unified diff carries large parts of the file it changes). What this
repository does give you is the Metal layer, the platform code we wrote, the local lobby
server and the tools.

## Quick start

You need an Apple Silicon Mac with macOS 13 or newer, the Xcode Command Line Tools
(`xcode-select --install`) and Python 3.9 or newer. Nothing from Homebrew.

```sh
git clone https://github.com/redpersongpt/combat-arms-metal-port.git
cd combat-arms-metal-port
./setup.sh --source /path/to/your/Source --game /path/to/your/client/Game
```

`--source` is your copy of the source tree: the folder that holds `ENGINE/` and `GAME/`
(`CombatArms_UC/CombatArms`), or any folder above it. `--game` is your client's `Game`
folder, the one with the `.REZ` files. Paths with spaces are fine.

The script:

1. checks the machine and the tools;
2. finds `ENGINE/runtime/render_a/src/sys/d3d/d3d_device_wrapper.h` in your tree and links the
   tree to `Source/src/CombatArms_UC/CombatArms`, where the build looks for it (a symlink,
   your tree is not copied or changed);
3. builds `native/d3d9metal/build/libd3d9metal.a` and the `hello_d3d9` example;
4. compiles your unmodified `CDirect3DDevice9Wrapper` against the Metal headers, once on its
   own and once with the engine's compat layer, the way the engine build includes it;
5. draws one frame offscreen with the example and saves it to
   `native/d3d9metal/build/hello_d3d9.png`;
6. extracts the shaders and textures the tests need from your `SHADERS.rez`, `PS.rez` and
   `UI_SCR_Common.rez` into `.cache/game`, then runs the render checks (260 with the game files, all passing on our machine);
7. writes `native/d3d9metal/build/d3d9metal.mk` with the flags for your own build.

Everything it creates stays inside the checkout and is ignored by git. Run it again at any
time. Leave out `--game` (or pass `--skip-tests`) to skip the render checks: 30 of them need
the game's real shader and texture files.

If you already have an extracted `Game` folder (with `SHADERS/FULLSCREEN/` inside), pass that
as `--game` and nothing is extracted.

## Using the Metal layer in your build

The layer replaces the DirectX SDK on macOS. Your D3D9 code stays as it is.

**Headers.** Put the shell folder and the layer's include folder in front of everything else.
`<d3d9.h>`, `<d3dx9.h>`, `<dxerr.h>` and the rest then resolve to the Metal versions:

```make
include /path/to/combat-arms-metal-port/native/d3d9metal/build/d3d9metal.mk

CPPFLAGS += $(D3D9METAL_CPPFLAGS)
LDLIBS   += $(D3D9METAL_LIBS)
```

**The window.** A Cocoa view has no `HWND`. Hand the layer your view's `CAMetalLayer` before
`CreateDevice`, and pass `nullptr` there for an offscreen device. That is the only call that
is not plain Direct3D 9:

```objc
D3D9MSetPresentationLayer((__bridge void*)metalLayer);

IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
d3d->CreateDevice(0, D3DDEVTYPE_HAL, nullptr, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &dev);
```

`native/d3d9metal/examples/hello_d3d9.mm` is a complete program in about 130 lines, with a
window and an offscreen mode. Build it with `make -C native/d3d9metal example`.

**What it covers.** The fixed function pipeline (turned into MSL at run time and cached),
`*UP` draws, vertex blending, render targets, stencil, state blocks, DXT1 to DXT5 and the
usual 16 and 32 bit formats, cube maps, queries, gamma ramps, and the D3DX parts the renderer
uses: math, texture loading and saving, and effects. Effects and `ps.1.x` shaders are not
compiled from HLSL. The game's 7 `.fx` and 3 `.psh` files are ported to MSL by hand and
recognised by a hash of their source text (`src/d3dx_fxlib.cpp`). Any other effect fails with
a message that says so.

**Useful switches.**

| Variable | Effect |
|---|---|
| `MTL_DEBUG_LAYER=1` | Metal API validation (the tests pass with it on) |
| `D3D9M_DUMP_RT=/tmp/rt` | writes every offscreen render target 0 to `/tmp/rt_NN.png` when it is released |
| `D3D9M_SHADER_SALT=x` | skips the system shader cache, to measure cold compiles |
| `D3D9M_GAME_DIR=dir` | where the tests find the extracted game files |

The layer's own README (`native/d3d9metal/README.md`, in Turkish) lists every file and
design decision.

## What's here

| Path | What it is | Builds alone |
|---|---|---|
| `native/d3d9metal` | Direct3D 9 on Metal, described above | yes |
| `native/compat` | Win32 and MSVC CRT compatibility layer: types, threads, events, INI files, a 16-bit `wchar_t` CRT (`wcrt16`), MSVC `printf` semantics, ATL/CString shims | as a library |
| `native/sound` | A mixer behind the Miles Sound System `AIL_*` API the engine calls, on CoreAudio | with the engine |
| `native/engine` | macOS platform code for the engine: Cocoa window and input, DirectInput 8 on Cocoa events, GDI text on CoreText, data paths, test drivers | no |
| `native/game` | Game side additions: bot navigation and parkour for One Man Army and TAG, compatibility headers, test probes | no |
| `native/viewer` | `caviewer`, a Metal viewer for `.LTB` models with skeletal animation and `.DTX` textures | needs Twofish code, see below |
| `native/mk`, `native/Makefile` | The build: stages the original sources (CP949 to UTF-8, CRLF to LF), applies patches, builds every module for arm64 | no |
| `native/tests` | Unit tests for the compat layer and an end to end suite that drives the real client offscreen | partly |
| `native/package` | Builds `CombatArms.app` and a DMG from a finished build | no |
| `MacPort/cae-lobby` | Local auth and lobby server for single player: account, shop, inventory, gift boxes, room flow. Started as a macOS port of the CAE emulator | builds, needs shop data to run |
| `MacPort/tools/ltb` | `.LTB` to glTF (`.glb`) converter for Blender, pure Python | yes |
| `MacPort/tools/rez.py` | Lists and extracts `.REZ` archives | yes |
| `MacPort/tools/bak2json` | Reads SQL Server 2022 `.bak` files directly and exports tables as JSON | yes |
| `MacPort/tools/*` | Older tools from the Wine based version: Rosetta WoW64 patcher, config localizer, profile helpers | yes |
| `windows/` | Packaging experiment for a Windows build of the launcher and lobby | no |
| `docs/banner` | The header image above and the script that draws it | yes |

Most internal notes (`NATIVE_PORT.md`, `native/README.md`, `native/PLAN_*.md` and the READMEs
in subfolders) are in Turkish, the language the project was worked in.

### The other parts that build alone

The lobby server builds with `make` in `MacPort/cae-lobby`, but it will not start without the
shop tables (`master/*.json` under `--data DIR`), and its `make test` needs them too. That data
comes from the game's own database and is not shipped. `MacPort/tools/bak2json` is the exporter
we used to make it.

The model converter needs only Python:

```sh
python3 MacPort/tools/ltb/ltb2gltf.py /path/to/Game/MODELS/SomeModel.ltb out.glb
```

The viewer and `MacPort/tools/cafish` need a Twofish implementation with the `twofish_*` names
in `MacPort/tools/cafish/`, and the game's key and IV in `CA_TWOFISH_KEY` and `CA_TWOFISH_IV`.

## What's not here

- Any Combat Arms client or server file: `.REZ`, `.LTB`, `.DTX`, sounds, movies, configs,
  executables, DLLs, the Miles and Bink binaries.
- The original engine and game sources, and our patches to them (`native/patches/`).
- Platform files adapted from the original Windows code:
  `native/engine/sys/mac/{de_file.cpp, dsys_interface.cpp, ifaces_mac.cpp, lthread.cpp,
  lthread.h, ltlibraryloader.cpp, winsync.h, wsinterface_mac.cpp}` and
  `native/engine/sys/mac/app/{client_app.cpp, dinput_mac.h, host_cmdline.cpp}`.
- The game's encryption keys.
- The Twofish and Blowfish code that came with the game.
- The lobby's shop and item data (`MacPort/cae-lobby/data/`).
- Screenshots and renders of the game.

Your game files stay out of git: `.gitignore` covers `Source/`, `MacPort/Client/`, `.cache/`,
`*.rez`, `*.ltb`, `*.dtx` and the rest.

## The full client

`native/mk/config.mk` expects the sources at `Source/src/CombatArms_UC/CombatArms` (where
`setup.sh` links them) and the patches at `native/patches/`. With both in place:

```sh
cd native
make -j8
make ENGINE_RENDERER=d3d client
sh package/build_app.sh
```

The port was developed against the Brazilian client, version 1709.01. Other regions and
versions were not tested.

## Credits

- `MacPort/cae-lobby` started as a port of the CAE emulator by Andrey Zhukov
  (MIT No Attribution). See `NOTICE`.
- Twofish was designed by Bruce Schneier, John Kelsey, Doug Whiting, David Wagner, Chris Hall
  and Niels Ferguson.

## License

MIT for the code in this repository, see `LICENSE`. It covers our code only and gives you no
rights to Combat Arms itself or to any of its files.
