<p align="center">
  <img src="docs/banner/banner.png" alt="Combat Arms Metal Port" width="100%">
</p>

<p align="center">
  <a href="#getting-started">Getting started</a> &nbsp;·&nbsp;
  <a href="#using-d3d9metal-in-your-own-build">Using d3d9metal</a> &nbsp;·&nbsp;
  <a href="#whats-in-the-repo">What's in the repo</a> &nbsp;·&nbsp;
  <a href="#license">License</a>
</p>

I wanted to play Combat Arms on my Mac without Wine, so I started porting the PC client to
Apple Silicon. It runs natively on arm64 and draws with Metal instead of Direct3D 9.

On my M2 Pro it logs in to a small local lobby, the shop and inventory work, and you can play
Fireteam, One Man Army and TAG against bots. It's single player only, online play isn't a goal.

The part most people will care about is `native/d3d9metal`: the bit of Direct3D 9 that the
LithTech Jupiter EX renderer uses, rebuilt on top of Metal. If you have the game's source tree
you can plug it in with one script.

The game's source code and the patches I apply to it aren't in this repo, and neither are any
game files. Bring your own. This is a fan project and isn't affiliated with the game's owners.

## Getting started

You need an Apple Silicon Mac on macOS 13 or later, the Xcode command line tools
(`xcode-select --install`) and Python 3.9+. No Homebrew packages.

```sh
git clone https://github.com/redpersongpt/combat-arms-metal-port.git
cd combat-arms-metal-port
./setup.sh --source /path/to/Source --game /path/to/client/Game
```

`--source` is the folder that has `ENGINE/` and `GAME/` in it, or anything above it.
`--game` is the client's `Game` folder with the `.REZ` files. Spaces in paths are fine.

What the script does:

- symlinks your source tree to `Source/src/CombatArms_UC/CombatArms`, which is where the build
  looks (nothing gets copied or changed)
- builds `libd3d9metal.a` and a tiny example
- compiles the renderer's own `d3d_device_wrapper.h`, untouched, against the Metal headers
- renders one frame with the example to `native/d3d9metal/build/hello_d3d9.png`
- pulls the shaders and textures the tests need out of `SHADERS.rez`, `PS.rez` and
  `UI_SCR_Common.rez` into `.cache/game` and runs the render tests (260 of them, all green
  on my machine)
- writes `native/d3d9metal/build/d3d9metal.mk` with the flags for your own build

Everything it creates stays in the checkout and is gitignored, so you can rerun it whenever.
Skip `--game` (or pass `--skip-tests`) if you just want the build. If you already have an
extracted `Game` folder, point `--game` at that and nothing gets extracted.

## Using d3d9metal in your own build

Your D3D9 code doesn't change. Include the generated makefile and the usual `<d3d9.h>`,
`<d3dx9.h>` and `<dxerr.h>` resolve to the Metal versions:

```make
include /path/to/combat-arms-metal-port/native/d3d9metal/build/d3d9metal.mk

CPPFLAGS += $(D3D9METAL_CPPFLAGS)
LDLIBS   += $(D3D9METAL_LIBS)
```

The one extra call: a Cocoa view has no `HWND`, so hand over your `CAMetalLayer` before
creating the device. Pass `nullptr` and you get an offscreen device.

```objc
D3D9MSetPresentationLayer((__bridge void*)metalLayer);

IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
d3d->CreateDevice(0, D3DDEVTYPE_HAL, nullptr, D3DCREATE_HARDWARE_VERTEXPROCESSING, &pp, &dev);
```

`native/d3d9metal/examples/hello_d3d9.mm` is a full program (about 130 lines) that does this
in a window or offscreen. `make -C native/d3d9metal example` builds it.

It covers the fixed function pipeline (turned into MSL at runtime and cached), `*UP` draws,
vertex blending, render targets, stencil, state blocks, DXT1 to DXT5, cube maps, queries,
gamma ramps, and the D3DX pieces the renderer uses: math, texture load/save and effects.
Effects and `ps.1.x` shaders aren't compiled from HLSL. The game's 7 `.fx` and 3 `.psh` files
were ported to MSL by hand and get matched by a hash of their source (`src/d3dx_fxlib.cpp`).
Anything else fails with a message telling you so.

Handy environment variables:

| Variable | What it does |
|---|---|
| `MTL_DEBUG_LAYER=1` | turns on Metal validation (tests pass with it) |
| `D3D9M_DUMP_RT=/tmp/rt` | saves each offscreen render target 0 to `/tmp/rt_NN.png` when it's released |
| `D3D9M_SHADER_SALT=x` | bypasses the system shader cache, for timing cold compiles |
| `D3D9M_GAME_DIR=dir` | where the tests look for extracted game files |

More detail in `native/d3d9metal/README.md` (Turkish).

## What's in the repo

| Path | What it is |
|---|---|
| `native/d3d9metal` | Direct3D 9 on Metal |
| `native/compat` | Win32 and MSVC CRT shims: types, threads, events, INI files, a 16-bit `wchar_t` CRT, MSVC `printf` behaviour, ATL/CString bits |
| `native/sound` | A mixer behind the Miles `AIL_*` calls the engine makes, on CoreAudio |
| `native/engine` | macOS side of the engine: Cocoa window and input, DirectInput on Cocoa events, GDI text on CoreText, test drivers |
| `native/game` | Bot navigation and parkour for One Man Army and TAG, plus compat headers and test probes |
| `native/viewer` | `caviewer`, a Metal viewer for `.LTB` models and `.DTX` textures |
| `native/mk`, `native/Makefile` | The build: stages the sources (CP949 to UTF-8, CRLF to LF), applies patches, builds for arm64 |
| `native/tests` | Compat layer tests and an end to end suite that drives the client offscreen |
| `native/package` | Turns a build into `CombatArms.app` and a DMG |
| `MacPort/cae-lobby` | Local login and lobby server: account, shop, inventory, gift boxes, rooms. Started as a macOS port of CAE |
| `MacPort/tools` | `ltb2gltf` (models to `.glb` for Blender), `rez.py` (REZ archives), `bak2json` (reads SQL Server `.bak` files without SQL Server) and some older Wine-era helpers |
| `windows/` | An experiment with a Windows build of the launcher and lobby |

Most notes in the subfolders are in Turkish since that's what I write in.

A few things only work with stuff you bring yourself. The lobby needs the shop tables
(`master/*.json`), which come from the game's database. The viewer and `cafish` need a Twofish
implementation in `MacPort/tools/cafish/` and the game's key and IV in `CA_TWOFISH_KEY` /
`CA_TWOFISH_IV`. The full client needs the source tree plus `native/patches/`:

```sh
cd native
make -j8
make ENGINE_RENDERER=d3d client
sh package/build_app.sh
```

I worked against the Brazilian client, version 1709.01. Other versions probably won't line up.

## Thanks

`MacPort/cae-lobby` grew out of CAE by Andrey Zhukov (MIT No Attribution), see `NOTICE`.

## License

MIT, see `LICENSE`. It covers the code here, not the game.
