[![GitHub Release](https://img.shields.io/github/v/release/TheSuperHackers/GeneralsGameCode?include_prereleases&sort=date&display_name=tag&style=flat&label=Release)](https://github.com/TheSuperHackers/GeneralsGameCode/releases)
![GitHub milestone details](https://img.shields.io/github/milestones/progress-percent/TheSuperHackers/GeneralsGameCode/3)
![GitHub milestone details](https://img.shields.io/github/milestones/progress-percent/TheSuperHackers/GeneralsGameCode/1)
![GitHub milestone details](https://img.shields.io/github/milestones/progress-percent/TheSuperHackers/GeneralsGameCode/4)
![GitHub milestone details](https://img.shields.io/github/milestones/progress-percent/TheSuperHackers/GeneralsGameCode/5)
![GitHub milestone details](https://img.shields.io/github/milestones/progress-percent/TheSuperHackers/GeneralsGameCode/6)

[![GitHub issues by-label](https://img.shields.io/github/issues/TheSuperHackers/GeneralsGameCode/bug?style=flat&label=Bug%20Issues&labelColor=%23c4c4c4&color=%23424242)](https://github.com/TheSuperHackers/GeneralsGameCode/issues?q=label%3ABug)
[![GitHub issues by-label](https://img.shields.io/github/issues/TheSuperHackers/GeneralsGameCode/enhancement?style=flat&label=Enhancement%20Issues&labelColor=%23c4c4c4&color=%23424242)](https://github.com/TheSuperHackers/GeneralsGameCode/issues?q=label%3AEnhancement)
[![GitHub issues by-label](https://img.shields.io/github/issues/TheSuperHackers/GeneralsGameCode/major?style=flat&label=Major%20Issues&labelColor=%23c4c4c4&color=%23424242)](https://github.com/TheSuperHackers/GeneralsGameCode/issues?q=label%3AMajor)
[![GitHub issues by-label](https://img.shields.io/github/issues/TheSuperHackers/GeneralsGameCode/critical?style=flat&label=Critical%20Issues&labelColor=%23c4c4c4&color=%23424242)](https://github.com/TheSuperHackers/GeneralsGameCode/issues?q=label%3ACritical)
[![GitHub issues by-label](https://img.shields.io/github/issues/TheSuperHackers/GeneralsGameCode/blocker?style=flat&label=Blocker%20Issues&labelColor=%23c4c4c4&color=%23424242)](https://github.com/TheSuperHackers/GeneralsGameCode/issues?q=label%3ABlocker)

# Welcome to the Generals Game Code Project

GeneralsGameCode is a community-driven project aimed at fixing, modernizing, and improving the classic RTS game,
*Command & Conquer: Generals* and its expansion *Zero Hour*. This repository contains the source code for both games
(with a primary focus on *Zero Hour*) and runs **natively on Windows, macOS (Apple Silicon & Intel), and Linux
(x86_64 & ARM64)**.

Additionally, there is a complementary project repository for fixing and improving game data and assets such as
INI scripts, GUI, AI, maps, models, textures, audio, and localization. You can find it
[here](https://github.com/TheSuperHackers/GeneralsGamePatch/) and contribute to it as well.

## Project Overview

The game was originally developed in 2003 as a 32-bit Windows-only application using Visual Studio 6, C++98, DirectX 8,
DirectInput, Miles Sound System, and Bink Video. This project modernizes the codebase to **C++20** across MSVC
(Visual Studio 2022), Clang, and GCC, and supports:

- **Native 64-bit macOS & Linux builds** powered by a portable **SDL3 + bgfx + OpenAL Soft + FFmpeg** stack (Metal on
  macOS, OpenGL on Linux).
- **Retail-compatible 32-bit Windows builds** maintaining compatibility with original *Generals* 1.08 and *Zero Hour*
  1.04 (plus an opt-in cross-platform SDL + bgfx build on Windows).

## How Native macOS & Linux Support Was Achieved

Rather than running through translation layers or Wine, every Windows-only and 32-bit proprietary subsystem in the SAGE
engine has been abstracted behind clean CMake-selectable backends (`cmake/config-build.cmake`). On Windows, the
original Win32/DirectX 8 stack remains the default for retail compatibility; on macOS and Linux, CMake automatically
selects the native 64-bit cross-platform stack with zero extra flags.

| Subsystem | Original (Win32 x86) | Native Cross-Platform Stack | CMake Selector |
|---|---|---|---|
| **Platform / Window / Input** | Win32 (`WinMain`, `WndProc`), DirectInput 8, Win32 timers & clipboard | **SDL3** (`AppMain.cpp`, `SDLGameEngine`, `SDLKeyboard`, Cocoa / X11 / Wayland) | `RTS_PLATFORM=sdl` |
| **Graphics / Renderer** | DirectX 8 fixed-function (`WW3D2`) | **bgfx** via `IRenderBackend` RHI seam (Metal on macOS, OpenGL on Linux, D3D11/OpenGL on Windows) | `RTS_RENDERER=bgfx` |
| **Shaders & Textures** | DX8 fixed-function pipeline & D3DX8 | Precompiled `.sc` uber-shaders via `shaderc`, `bimg`/`bx` (DDS/DXT1–5) & `stb`, `WWMath` | *(bundled with bgfx)* |
| **UI Font Rasterization** | Win32 GDI (`CreateFont` / DIB) | **stb_truetype** dynamic HiDPI glyph atlases (`render2dsentence_bgfx.cpp`) | *(bundled with bgfx)* |
| **Audio** | Miles Sound System (32-bit) | **OpenAL Soft** (`OpenALAudioManager`) with FFmpeg audio decoding | `RTS_AUDIO=openal` |
| **Video Playback** | Bink Video SDK (32-bit) | **FFmpeg** (`FFmpegVideoPlayer`: `libavformat`, `libavcodec`, `libswscale`, `libswresample`) | `RTS_VIDEO=ffmpeg` |
| **Configuration Storage** | Windows Registry (`HKLM` / `HKCU`) | Flat `RegistrySettings.ini` via `RegistryStore` (`SDL_GetPrefPath`) | *(automatic)* |
| **Filesystem** | Win32 File APIs | `StdLocalFileSystem` with `\` → `/` normalization and case-insensitive path resolution | *(automatic)* |
| **Threading & Sync** | Win32 `CRITICAL_SECTION`, threads, `Interlocked*`, SEH | C++20 `std::recursive_mutex`, `std::thread`, `std::atomic` | *(automatic)* |
| **Networking & Downloads** | Winsock2, `GetAdaptersInfo`, custom FTP client | POSIX sockets (`getifaddrs` / `getaddrinfo`), **libcurl** (`WWDownload`), **OpenSpy** (`server.cnc-online.net`) | *(automatic)* |
| **Unicode / Localization** | Win32 NLS / `icu.dll` | **ICU4C** (`deps_icu`) | *(automatic)* |
| **Embedded Browser & COM** | IE ActiveX / COM / ATL (`W3DWebBrowser`) | Removed from game targets; external URLs redirect via `SDL_OpenURL` | *(automatic)* |

### Key Architectural Milestones

- **Renderer Abstraction (`IRenderBackend` + `bgfx`)**: `DX8Wrapper` and WW3D2 were decoupled behind an abstract
  rendering backend (`Core/Libraries/Source/WWVegas/WW3D2/IRenderBackend.h`) implemented by `BgfxBackend`. Fixed-function
  DirectX 8 states are translated onto build-time compiled uber-shaders (`solid`, `vcolor`, `triangle`, `tex_lit`,
  `tex_mlit`, `tex2`, `terrain`), with explicit multi-view submission ordering (`3D World` → `Particles` → `2D HUD`),
  Retina/HiDPI backing-scale alignment (`CAMetalLayer` on macOS, `SDL_GetWindowSizeInPixels`), and `stb_truetype` glyph
  atlases replacing Win32 GDI text rendering.
- **64-bit (LP64) & Determinism Audit**: Fixed silent 32-bit Windows ABI assumptions across both `Generals` and
  `GeneralsMD`, including `DWORD`/`long` (4 bytes on Win32 vs. 8 bytes on LP64) in FVF vertex strides and binary I/O,
  2-byte on-disk UCS-2 `.csf` string tables vs. 4-byte `wchar_t`, pointer/integer casts, and x86-only hardware probes
  (replacing `GlobalMemoryStatus`/RDTSC with POSIX `sysctl`/`sysconf` so LOD detection works on Apple Silicon and Linux).
  Floating-point FMA contraction is disabled (`-ffp-contract=off`) to preserve deterministic math parity with MSVC.
- **POSIX Filesystem, Config & Native Packaging**: `StdLocalFileSystem` handles Windows backslash paths and resolves
  loose files case-insensitively on case-sensitive Unix filesystems. `RegistryStore` persists settings in
  `RegistrySettings.ini` (including locating vanilla Generals' `INI.big` for Zero Hour), `WorkingDirectory` integrates
  with `SDL_GetBasePath()`, and macOS builds produce native `MACOSX_BUNDLE` `.app` bundles (`generalszh.app` and
  `generalsv.app`).

For the full phased design notes and porting details, see [docs/CrossPlatformPort-Plan.md](docs/CrossPlatformPort-Plan.md)
and [docs/Port-Blueprint-Win32-to-64bit-Unix.md](docs/Port-Blueprint-Win32-to-64bit-Unix.md).

## Current Focus and Future Plans

Here's an overview of our current focus and future plans:

- **Modernizing the Codebase**: Transitioning to modern C++ standards and refactoring legacy code.
- **Critical Bug Fixes**: Fixing game-breaking issues (e.g., crashes, memory corruption, LP64 bugs).
- **Minor Bug Fixes**: Addressing minor bugs (e.g., UI issues, graphical glitches).
- **Cross-Platform Parity & Polish**: Continuing to refine the native macOS and Linux ports (BGFX renderer parity,
  projected fog-of-war/shroud shaders, OpenAL audio polish, and automated CI coverage).
- **Engine Improvements**: Enhancing the game engine to improve performance and stability.
- **Client-Side Features**: Enhancing the game's client with features such as an improved replay viewer and UI updates.
- **Multiplayer Improvements**: Implementing a new game server and an upgraded matchmaking lobby.
- **Tooling Improvements**: Developing new or improving existing tools for modding and game development.
- **Community-Driven Improvements**: Incorporating features, updates, and changes based on player feedback.

## Running the Game

To run *Generals* or *Zero Hour* on **Windows, macOS, or Linux**, you need a legally-owned copy of the original game
assets (the `.big` archives and `Data/` folder) — this repository does not ship game content. The easiest way to obtain
them is *Command & Conquer The Ultimate Collection* on [Steam](https://store.steampowered.com/bundle/39394).

- **Zero Hour requires vanilla Generals' base data** (`INI.big`) in addition to Zero Hour's own files (`INIZH.big`).
- **Windows**: Download the latest release from [GitHub Releases](https://github.com/TheSuperHackers/GeneralsGameCode/releases)
  or build from source, extract into your game directory, and follow the [Wiki](https://github.com/TheSuperHackers/GeneralsGameCode/wiki).
- **macOS**: Use `./scripts/run-game.sh` to stage your original assets into the `.app` bundle's `Contents/Resources/`
  and configure vanilla Generals' `InstallPath`, after which you can launch via `./scripts/run-game.sh` or
  `open build_bgfx/GeneralsMD/generalszh.app`.
- **Linux**: Launch the compiled binary pointing at your original assets with `-setCwd` and `-dataDir` (or place the
  binary in your game folder and configure `InstallPath` in `~/.local/share/EA/Generals/RegistrySettings.ini`).

Per-user data (saves, replays, screenshots, options) and config files are stored in platform-native locations:

| Platform | User Data Directory | Registry INI (`RegistryStore`) |
|---|---|---|
| **Windows** | `%USERPROFILE%\Documents\Command and Conquer Generals [Zero Hour] Data\` | Windows Registry (auto-migrated to `RegistrySettings.ini` in SDL builds) |
| **macOS** | `~/Library/Application Support/Command and Conquer Generals[ Zero Hour]/` | `~/Library/Application Support/EA/Generals[ZeroHour]/RegistrySettings.ini` |
| **Linux** | `~/.generals/` and `~/.generals-zh/` | `~/.local/share/EA/Generals[ZeroHour]/RegistrySettings.ini` (`$XDG_DATA_HOME`) |

## Joining the Community

You can chat and discuss the development of the project on our [Discord channel](https://www.community-outpost.com/discord) to get the latest updates,
report bugs, and contribute to the project!

## Building the Game Yourself

Building from source produces two game targets across all three platforms:

- `z_generals` → *Zero Hour* (`generalszh.exe` on Windows, `generalszh.app` on macOS, `generalszh` on Linux)
- `g_generals` → *Generals* (`generalsv.exe` on Windows, `generalsv.app` on macOS, `generalsv` on Linux)

All platforms require **CMake ≥ 3.28**, **Git**, and a **C++20 compiler**. On macOS and Linux, `bgfx`, `bx`, `bimg`,
`stb`, `gamespy`, `lzhl`, and `gamemath` are fetched automatically via CMake `FetchContent` if not already installed.

For additional Windows toolchains (VS6, CLion, MinGW), see also the [Wiki build guides](https://github.com/TheSuperHackers/GeneralsGameCode/wiki/build_guides).

---

### Windows

#### Prerequisites
- [Visual Studio 2022](https://visualstudio.microsoft.com/) with the **Desktop development with C++** workload (includes MSVC, CMake, and Ninja)
- [Git](https://git-scm.com/)
- Optional: [vcpkg](https://github.com/microsoft/vcpkg) with `VCPKG_ROOT` set (for the `win32-vcpkg` preset or SDL + bgfx builds)

#### Build (Retail-Compatible 32-bit Win32 / DirectX 8 — Default)
From a **Developer Command Prompt / PowerShell for VS 2022**:

```bash
cmake --preset win32
cmake --build build/win32 --config Release
```

Or with vcpkg:

```bash
cmake --preset win32-vcpkg
cmake --build --preset win32-vcpkg
```

Outputs are written to `build/win32/GeneralsMD/Release/generalszh.exe` and `build/win32/Generals/Release/generalsv.exe`.
Additional presets include `win32-debug`, `win32-profile`, `mingw-w64-i686`, and `vc6` (for strict retail replay compatibility).

#### Optional: Windows Cross-Platform Stack (SDL3 + BGFX, 64-bit)
To build the modern SDL3 + bgfx + OpenAL + FFmpeg stack on 64-bit Windows, make sure `sdl3`, `openal-soft`, `ffmpeg`,
and `curl` are installed in your vcpkg/CMake prefix (in `vcpkg.json` those ports are currently gated to `!windows` so
retail Windows builds stay lightweight):

```bat
cmake -S . -B build_bgfx_win64 -G "Visual Studio 17 2022" -A x64 ^
  -DCMAKE_PREFIX_PATH="<path-to-windows-deps>" ^
  -DRTS_PLATFORM=sdl -DRTS_RENDERER=bgfx -DRTS_AUDIO=openal -DRTS_VIDEO=ffmpeg ^
  -DRTS_WINDOWS_64BIT=ON
cmake --build build_bgfx_win64 --config Release --target z_generals g_generals
```

---

### macOS (Apple Silicon & Intel)

macOS builds native 64-bit `.app` bundles backed by **Metal** (via `bgfx`), **SDL3**, **OpenAL Soft**, and **FFmpeg**.

#### Prerequisites
1. Install Xcode Command Line Tools:
   ```bash
   xcode-select --install
   ```
2. Install dependencies with [Homebrew](https://brew.sh/):
   ```bash
   brew install cmake ninja pkg-config sdl3 openal-soft ffmpeg icu4c
   ```
   *(Homebrew's keg-only `openal-soft` and `icu4c` prefixes are detected automatically by CMake.)*

#### Option 1: Helper Scripts (Recommended)
`scripts/build-osx.sh` configures, builds, and ad-hoc codesigns the `.app` bundles (required on Apple Silicon so
macOS does not terminate unsigned binaries with `SIGKILL`):

```bash
./scripts/build-osx.sh --target both    # Build both generalszh.app and generalsv.app (default)
./scripts/build-osx.sh --target zh      # Build Zero Hour only
```

Stage your original assets and launch with `scripts/run-game.sh`:

```bash
./scripts/run-game.sh \
  --assets "/path/to/Install/ZeroHour" \
  --generals-assets "/path/to/Install/Generals"
```

- Pass `--target generals` to stage/run vanilla *Generals*.
- Create a gitignored `.env` file at the repo root with `ASSETS_DIR=...` and `GENERALS_ASSETS_DIR=...` to persist paths.
- Forward game flags after `--` (e.g., `./scripts/run-game.sh -- -win`).
- Once assets are staged into `Contents/Resources/`, you can also launch directly via Finder or Terminal:
  ```bash
  open build_bgfx/GeneralsMD/generalszh.app
  open build_bgfx/Generals/generalsv.app
  ```

#### Option 2: Manual CMake Build
Non-Windows hosts select `sdl` / `bgfx` / `openal` / `ffmpeg` automatically:

```bash
cmake -S . -B build_bgfx -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build_bgfx --target z_generals g_generals -j

# Ad-hoc codesign (required on Apple Silicon):
codesign --force --deep --timestamp=none --sign - build_bgfx/GeneralsMD/generalszh.app
codesign --force --deep --timestamp=none --sign - build_bgfx/Generals/generalsv.app
```

*(See [README-multi-os.md](README-multi-os.md) for additional macOS script options and troubleshooting.)*

---

### Linux

Linux supports **native 64-bit builds** (OpenGL on X11/Wayland via `bgfx` + SDL3 + OpenAL Soft + FFmpeg), as well as
the legacy Docker cross-compiler for Windows/Wine executables.

#### Native Linux Prerequisites
Install a C++20 compiler (GCC or Clang), CMake ≥ 3.28, Ninja, `pkg-config`, Git, system TrueType fonts, and the dev
packages for SDL3, OpenAL Soft, FFmpeg, ICU4C (≥ 59), libcurl, zlib, OpenGL, and X11:

- **Debian / Ubuntu** *(Debian 13+ / Ubuntu 25.04+ with `libsdl3-dev`)*:
  ```bash
  sudo apt update && sudo apt install -y \
    build-essential cmake ninja-build pkg-config git \
    libsdl3-dev libopenal-dev \
    libavformat-dev libavcodec-dev libavutil-dev libswscale-dev libswresample-dev \
    libicu-dev libcurl4-openssl-dev zlib1g-dev \
    libgl-dev libx11-dev fonts-dejavu-core
  ```
  *(On older Debian/Ubuntu releases without `libsdl3-dev`, either install SDL3 from source or pass `-DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"` so vcpkg builds the Linux dependencies from `vcpkg.json`.)*

- **Fedora**:
  ```bash
  sudo dnf install -y \
    gcc-c++ cmake ninja-build pkgconf-pkg-config git \
    SDL3-devel openal-soft-devel ffmpeg-free-devel \
    libicu-devel libcurl-devel zlib-devel \
    mesa-libGL-devel libX11-devel dejavu-sans-fonts
  ```
  *(If you use RPM Fusion for full codec support, replace `ffmpeg-free-devel` with `ffmpeg-devel`.)*

- **Arch Linux**:
  ```bash
  sudo pacman -S --needed \
    base-devel cmake ninja pkgconf git \
    sdl3 openal ffmpeg icu curl zlib \
    mesa libx11 ttf-dejavu
  ```

*(For native Wayland EGL support in `bgfx`, also install your distro's Wayland/EGL dev packages—e.g., `libwayland-dev libegl-dev` / `wayland-devel mesa-libEGL-devel` / `wayland`—and add `-DBGFX_WITH_WAYLAND=ON` at configure time.)*

#### Native Linux Configure, Build & Run
Non-Windows hosts automatically default to `RTS_PLATFORM=sdl`, `RTS_RENDERER=bgfx`, `RTS_AUDIO=openal`, and `RTS_VIDEO=ffmpeg`:

```bash
cmake -S . -B build_bgfx -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build_bgfx --target z_generals g_generals -j
```

*(If using vcpkg instead of system packages, add `-DCMAKE_TOOLCHAIN_FILE="$VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"` to the configure step.)*

Outputs are written to `build_bgfx/GeneralsMD/generalszh` and `build_bgfx/Generals/generalsv`. Run them directly
against your original game install directories:

```bash
# Run Zero Hour (pointing CWD at Zero Hour assets and -dataDir at vanilla Generals assets)
./build_bgfx/GeneralsMD/generalszh \
  -setCwd "/path/to/Install/ZeroHour" \
  -dataDir "/path/to/Install/Generals"

# Run vanilla Generals
./build_bgfx/Generals/generalsv -setCwd "/path/to/Install/Generals"
```

Alternatively, place the binary directly in your game folder and save vanilla Generals' path in
`~/.local/share/EA/Generals/RegistrySettings.ini` (`InstallPath=/path/to/Install/Generals`).

#### Linux (Docker Cross-Compile for Windows / Wine)
To build retail-compatible 32-bit Windows `.exe` binaries on Linux using the VC6/Wine container:

```bash
./scripts/docker-build.sh              # Build Windows executables in Docker
./scripts/docker-install.sh --detect   # Install to your game directory
```

---

### Running Tests

Both the GoogleTest unit test suites (`z_googletest`, `g_googletest`) and the standalone BGFX renderer smoke tests
(`tests_bgfx/tst_bgfx_*`) run on Windows, macOS, and Linux:

```bash
# macOS / Linux (native SDL + BGFX)
cmake -S . -B build_bgfx -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DRTS_BUILD_OPTION_TESTS=ON \
  -DRTS_BUILD_CORE_EXTRAS=ON
cmake --build build_bgfx --target z_googletest g_googletest -j
ctest --test-dir build_bgfx --output-on-failure

# Windows (VS2022)
cmake --preset win32 -DRTS_BUILD_OPTION_TESTS=ON
cmake --build --preset win32
ctest --preset win32
```

See [TESTING.md](TESTING.md) for replay verification, GoogleTest filters, and benchmarks.

### Dependency Management

The repository ships a vcpkg manifest (`vcpkg.json`) alongside system/Homebrew package discovery (`find_package` /
`pkg-config`) and CMake `FetchContent` for `bgfx`, `stb`, `gamespy`, `lzhl`, and `gamemath`. When using vcpkg,
dependency versions come from the `builtin-baseline` commit recorded in `vcpkg.json` (with per-port `overrides` when a
specific version is required). GitHub Actions consumes these ports through a vcpkg binary cache backed by a NuGet feed
on GitHub Packages, keyed by vcpkg's ABI hashes, so CI builds reuse prebuilt binaries instead of recompiling them.

### Profiling

Tracy profiling is supported in the CMake presets `win32-profile`, `win32-vcpkg-profile` and `mingw-w64-i686-profile`
(or via `-DRTS_BUILD_OPTION_PROFILE_TRACY=ON`).
Use `tracy-profiler.exe` from [Tracy v0.13.1](https://github.com/wolfpld/tracy/releases/tag/v0.13.1).
If you get an error when using Tracy, try removing `dbghelp.dll` from the game binary directory.

## Contributing

We welcome contributions to the project! If you’re interested in contributing, you need to have knowledge of C++. Join
the developer chat on Discord for more information on how to get started. Please make sure to read our
[Contributing Guidelines](CONTRIBUTING.md) before submitting a pull request. You can also check out 
the [Wiki](https://github.com/TheSuperHackers/GeneralsGameCode/wiki) for more detailed documentation.


## License & Legal Disclaimer

EA has not endorsed and does not support this product. All trademarks are the property of their respective owners.

This project is licensed under the [GPL-3.0 License](https://www.gnu.org/licenses/gpl-3.0.html), which allows you to
freely modify and distribute the source code under the terms of this license. Please see [LICENSE.md](LICENSE.md) 
for details.
