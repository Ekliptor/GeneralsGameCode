# Building & Running on macOS / Linux (SDL + BGFX)

The main [README](README.md) documents the Windows (VS2022) and Linux (Docker)
paths. This file covers the **cross-platform SDL + BGFX** build — the renderer
port that lets *Generals* and *Zero Hour* run natively on macOS (Apple Silicon
and Intel) and Linux.

- **ZH / Zero Hour** = the `GeneralsMD` target → binary `generalszh`
- **Generals (vanilla)** = the `Generals` target → binary `generalsv`

The port replaces the original DirectX 8 stack with a portable one:

| Concern  | Original (Windows) | Cross-platform build |
| -------- | ------------------ | -------------------- |
| Platform | Win32              | `RTS_PLATFORM=sdl`   |
| Renderer | DirectX 8          | `RTS_RENDERER=bgfx`  |
| Video    | Bink               | `RTS_VIDEO=ffmpeg`   |
| Audio    | Miles              | `RTS_AUDIO=openal`   |

---

## Prerequisites

You need a legally-owned copy of the **original game assets** — the `.big`
archives and `Data/` folder from a retail *Generals* / *Zero Hour* install.
Nothing in this repo ships game content.

Zero Hour additionally needs **vanilla Generals' base data** at runtime (it
loads `Data\INI\Default\GameData.ini` and other base INIs from `INI.big`), so
point the tooling at both installs.

Toolchain: a recent CMake, a C++23 compiler (Apple Clang on macOS), and the
vcpkg-managed dependencies the top-level build already pulls in.

---

## macOS

Two scripts do everything: `scripts/build-osx.sh` builds and codesigns the
`.app` bundles, and `scripts/run-game.sh` stages assets into the bundle and
launches it.

### 1. Build

```bash
scripts/build-osx.sh --target zh      # Zero Hour only
scripts/build-osx.sh --target both    # both games (default)
```

This configures the build dir (`build_bgfx` by default) with the
cross-platform CMake flags above, builds, and **ad-hoc codesigns** the bundle.
Ad-hoc signing (`-s -`) is required on Apple Silicon — unsigned binaries die
with `killed: 9`.

Useful flags: `--config Debug|RelWithDebInfo`, `--reconfigure`, `--clean`,
`-j N`, `--no-sign`. Run `scripts/build-osx.sh --help` for the full list.

Output bundles:

```
build_bgfx/GeneralsMD/generalszh.app   # Zero Hour
build_bgfx/Generals/generalsv.app      # Generals
```

### 2. Run

```bash
scripts/run-game.sh                    # launch Zero Hour (default target)
```

`run-game.sh` stages the original assets into the bundle's
`Contents/Resources/` (which `SDL_GetBasePath()` chdirs to at startup) and then
launches the executable. On first run you tell it where the assets are:

```bash
scripts/run-game.sh \
  --assets "/path/to/Install/ZeroHour" \
  --generals-assets "/path/to/Install/Generals"
```

- `--assets` — the ZH install (must contain `INIZH.big`).
- `--generals-assets` — the vanilla Generals install (must contain `INI.big`).
  ZH needs it for base-game INIs. If `--assets` points at
  `.../Install/ZeroHour`, the sibling `.../Install/Generals` is auto-detected
  and this flag can be omitted. The script writes the path into
  `~/Library/Application Support/EA/Generals/RegistrySettings.ini` as
  `InstallPath=...`, which the engine reads at load time.

Once staged, subsequent runs need no arguments — staging is skipped when
`INIZH.big` is already present in `Contents/Resources/`:

```bash
scripts/run-game.sh                    # re-launch, no staging
scripts/run-game.sh --restage          # force re-stage after asset changes
scripts/run-game.sh --target generals  # run vanilla Generals instead
```

Staging modes: `--mode symlink` (default, fastest, no extra disk), `copy`, or
`move`. Run `scripts/run-game.sh --help` for everything.

#### Persisting asset paths with `.env`

To avoid re-typing paths, create a gitignored `.env` at the repo root.
`run-game.sh` loads it automatically:

```sh
ASSETS_DIR="/path/to/Install/ZeroHour"
GENERALS_ASSETS_DIR="/path/to/Install/Generals"
```

CLI flags override `.env`; `.env` overrides nothing already set in the shell.

#### Forwarding arguments to the game

Anything after a `--` separator is passed verbatim to the executable:

```bash
scripts/run-game.sh -- -win                          # windowed
scripts/run-game.sh -- -screenshot /tmp/zh-menu.tga  # screenshot menu, skip intros
```

#### Launching the binary directly

Once assets are staged, you can skip the wrapper entirely:

```bash
build_bgfx/GeneralsMD/generalszh.app/Contents/MacOS/generalszh
```

### Typical loop

```bash
scripts/build-osx.sh --target zh   # rebuild after code changes
scripts/run-game.sh                # launch (assets already staged)
```

---

## Linux

Use the Docker-based flow from the main README:

```bash
./scripts/docker-build.sh              # build in a container
./scripts/docker-install.sh --detect   # install into your game folder
```

See the [Wiki build guides](https://github.com/TheSuperHackers/GeneralsGameCode/wiki/build_guides)
for native Linux builds.

---

## Configuring the build manually

Both helper scripts wrap a plain CMake invocation. To configure the
cross-platform build yourself:

```bash
cmake -S . -B build_bgfx \
  -DCMAKE_BUILD_TYPE=Release \
  -DRTS_PLATFORM=sdl \
  -DRTS_RENDERER=bgfx \
  -DRTS_VIDEO=ffmpeg \
  -DRTS_AUDIO=openal
cmake --build build_bgfx --target z_generals -j
```

Target names: `z_generals` (Zero Hour), `g_generals` (Generals). On macOS,
remember to ad-hoc codesign the resulting `.app` before running.

---

## Troubleshooting

- **`killed: 9` on launch (Apple Silicon)** — the bundle isn't codesigned.
  Rebuild with `scripts/build-osx.sh` (signs automatically) or run
  `codesign --force --deep --sign - <app>`.
- **"Uncaught Exception" loading `Data\INI\Default\GameData.ini`** — ZH can't
  find vanilla Generals' base data. Pass `--generals-assets DIR` (a folder
  containing `INI.big`), or make sure the registry `InstallPath` is set.
- **"does not look like a zh install"** — `--assets` must point at the folder
  containing `INIZH.big` (often `.../Install/ZeroHour`), not its parent.
- **Assets not updating** — staging is skipped when already present; force it
  with `scripts/run-game.sh --restage`.
