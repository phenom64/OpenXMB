<div align="center">

<a href="https://syndromatic.com">
  <img src="interfaceFX/GraphicsServer/SyndromaticOrb.png" alt="Syndromatic Logo" width="88"/>
</a>

# OpenXMB

**An open-source, cross-platform reimagining of Sony's XrossMediaBar (XMB)**  
Built in modern **C++23**, **Vulkan** (MoltenVK on macOS), and **SDL2** — powered by [**AuroreEngine**](https://github.com/phenom64/AuroreEngine).

[![Release](https://img.shields.io/badge/release-v0.4.0--beta.4-blue)](docs/releases/v0.4.0-beta.4.md)
[![License: GPLv3](https://img.shields.io/badge/license-GPLv3-green.svg)](LICENSE)
[![Platforms](https://img.shields.io/badge/platforms-Windows%20%7C%20Linux%20%7C%20macOS-lightgrey)](#downloads)

</div>

---

## Screenshots

<p align="center">
  <img src="docs/screenshots/beta4/settings.png" alt="OpenXMB XMB Settings screen with dynamic PS3 silk wave and frosted glass icons" width="49%"/>
  <img src="docs/screenshots/beta4/music-gaia.png" alt="OpenXMB Gaia 3D Earth music visualiser playing Daft Punk - Give Life Back to Music" width="49%"/>
</p>
<p align="center">
  <em>Top left: XMB Settings with the dynamic silk wave and glass icons · Top right: Gaia 3D Earth visualiser playing Daft Punk — Give Life Back to Music</em>
</p>

<p align="center">
  <img src="docs/screenshots/beta4/games.png" alt="OpenXMB Game column showing Steam, RPCS3, and PCSX2 titles with full-bleed Half-Life 2 artwork" width="49%"/>
  <img src="docs/screenshots/beta4/bombrush-boot.gif" alt="OpenXMB scrolling to Bomb Rush Cyberfunk and playing the HDR Gameboot animation" width="49%"/>
</p>
<p align="center">
  <em>Bottom left: Unified Game column (Steam, RPCS3, PCSX2, DuckStation, RetroArch) · Bottom right: Selecting Bomb Rush Cyberfunk and launching into the Gameboot animation</em>
</p>

---

## Highlights (Beta 4)

- **PS3-Accurate XMB Presentation:** Multi-pass silk ribbon shaders (`lines1` / `lines2`) with monthly & time-of-day palettes, sparkle particles, glass-refracted icons, PS3-timed navigation, backdrop blur dialogs, and unified PS3 top-right notification toasts.
- **Unified Game Library & Boot Experience:** Auto-discovers **Steam**, **RPCS3** (PS3), **PCSX2** (PS2), **DuckStation** (PS1), and **RetroArch** (with on-demand libretro core downloads), matches missing artwork via SteamGridDB, includes a PS1/PS2 Memory Card Utility with 3D save icons, and plays PS3-timed **Gameboot** animations (plus native PS3/PS2 logos when your own firmware/BIOS is configured, and swappable boot packs).
- **In-Game XMB & Trophies:** Press Guide / Home / `Ctrl+Shift+F1` over running games (Windows, X11, Wayland, macOS) to quit games, capture window-exact screenshots, or switch sessions. Includes a **Trophy Collection** for RPCS3 trophies and RetroAchievements with live unlock notices.
- **Friends, Chat & Discord Rich Presence:** Steam Friends column sorted in PS3 order (`In Game → Online → Away → Offline`) with live online/in-game toasts, **Discord Rich Presence** for native and emulated games, and **Discord & Steam Voice/Text Chat** directly inside OpenXMB's XMB-framed WebView (with microphone permissions enabled).
- **Remote Play (Sunshine, Moonlight & Steam):** Full **Network → Remote Play** client (auto-installs Moonlight from GitHub Releases, pairs with live 4-digit PINs, lists host apps, and launches streams as full In-Game XMB sessions) plus **Settings → Remote Play Settings** (Sunshine host control, PIN pairing, one-click *Add OpenXMB to Sunshine*, codec/FPS/bitrate settings, and Steam Remote Play / Remote Play Together).
- **Music Visualisers, Media & Optical Discs:** Three PS3-inspired music visualisers (**Wave** with live FFT, **Gaia** 3D Earth with clouds/atmosphere/night lights, and **Canyon**), GPU-accelerated FFmpeg video player, photo viewer, PDF/text viewer, widescreen embedded web browser (WebView2 / WKWebView / WebKitGTK), YouTube (VacuumTube) integration, and Audio CD / DVD / Blu-ray / PlayStation disc detection.
- **Signed Delta System Updates & 12 Languages:** Built-in **Settings → System Update** via GitHub Releases (`Default` / `Prerelease` channels) with minisign Ed25519 signature verification, `zstd` delta patching with automatic full-package fallback, atomic rollback staging, and full UI translations across 12 languages.

---

## Downloads

Pre-built packages are published on the [GitHub Releases](https://github.com/phenom64/OpenXMB/releases) page. See the [OpenXMB 0.4.0 Beta 4 release notes](docs/releases/v0.4.0-beta.4.md) for platform requirements, checksums, and known limitations.

- **Windows 10 / 11 (x86-64):** Portable ZIP (`OpenXMB-*-windows-x86_64.zip`)
- **Ubuntu 24.04 / SynOS (x86-64):** Debian package (`openxmb_*_amd64.deb`)
- **Linux (x86-64):** Portable archive (`OpenXMB-*-linux-x86_64.tar.gz`, glibc 2.39+)
- **macOS 15+ (Apple silicon & Intel):** Universal disk image (`OpenXMB-*-macos-universal.dmg`)

> Emulators, BIOS files, and console firmware are **not** bundled with OpenXMB. Install Steam, RPCS3, PCSX2, DuckStation, RetroArch, Sunshine, or Moonlight separately (or let OpenXMB's built-in installers fetch Moonlight, VacuumTube, and libretro cores).

---

## Building from Source

### Prerequisites

- **Git**, **CMake 3.28+**, **Ninja**, and **`glslangValidator`**
- **LLVM/Clang with C++23 module scanning** (`clang-scan-deps`) and `#embed` support:
  - **Linux:** Clang 19+ (paired with GCC 14's `libstdc++`)
  - **macOS:** Homebrew `llvm@20`
  - **Windows:** LLVM/Clang 20+ with Visual Studio 2022 Build Tools (Windows SDK) and [vcpkg](https://github.com/microsoft/vcpkg)
- **Vulkan 1.2+** drivers (MoltenVK on macOS)
- **Core libraries:** SDL2 (with Vulkan), SDL2_image, SDL2_mixer, FFmpeg (`avcodec`, `avformat`, `avutil`, `swscale`, `swresample`), FreeType, HarfBuzz, GLM, fmt, gettext, libarchive, zlib, zstd, libcurl, pugixml, nlohmann-json, Poppler (for PDF viewing)

See [docs/desktop-release.md](docs/desktop-release.md) for packaging, desktop workflow details, and headless validation.

### Linux (Ubuntu 24.04 / SynOS)

```bash
sudo apt update
sudo apt install build-essential git cmake ninja-build pkg-config \
    clang-19 clang-tools-19 g++-14 libvulkan-dev vulkan-utility-libraries-dev glslang-tools spirv-tools \
    libsdl2-dev libsdl2-image-dev libsdl2-mixer-dev \
    libavcodec-dev libavformat-dev libavutil-dev libswscale-dev libswresample-dev \
    libglm-dev libfreetype-dev libharfbuzz-dev libxmp-dev gettext libfmt-dev \
    libarchive-dev zlib1g-dev libzstd-dev libcurl4-openssl-dev libpugixml-dev \
    libx11-dev libxtst-dev libwebkit2gtk-4.1-dev libgtk-3-dev poppler-utils

git clone https://github.com/phenom64/OpenXMB.git
cd OpenXMB
CC=clang-19 CXX=clang++-19 cmake --preset default
cmake --build --preset default
sudo cmake --install build/default
```

### macOS

```bash
brew install cmake ninja pkg-config llvm@20 ffmpeg libxmp sdl2 sdl2_image sdl2_mixer \
    gettext fmt freetype harfbuzz glm libarchive zlib zstd pugixml vulkan-loader glslang molten-vk poppler

git clone https://github.com/phenom64/OpenXMB.git
cd OpenXMB
LLVM_PREFIX=$(brew --prefix llvm@20)
export PATH="$LLVM_PREFIX/bin:$PATH"
CC="$LLVM_PREFIX/bin/clang" CXX="$LLVM_PREFIX/bin/clang++" cmake --preset default
cmake --build --preset default
cmake --install build/default --prefix "/Applications/OpenXMB"
```

### Windows

Install LLVM/Clang 20+, Visual Studio 2022 Build Tools ("Desktop development with C++"), CMake 3.28+, Ninja, the [LunarG Vulkan SDK](https://vulkan.lunarg.com/), and vcpkg, then build with the `windows-vcpkg` preset:

```powershell
git clone https://github.com/phenom64/OpenXMB.git
cd OpenXMB
$env:VCPKG_ROOT = "<path-to-vcpkg>"
cmake --preset windows-vcpkg
cmake --build --preset windows-vcpkg
cmake --install build/windows-vcpkg --prefix "C:/OpenXMB"
```

When developing OpenXMB alongside a local AuroreEngine checkout, use the `windows-local-aurore` preset or pass `-DAUROREENGINE_LOCAL=<path-to-AuroreEngine>`.

### Build Options

| Option | Default | Description |
| --- | --- | --- |
| `ENABLE_VIDEO_PLAYER` | `ON` | FFmpeg-based video player with GPU YUV conversion |
| `ENABLE_BROWSER` | `OFF` (`ON` in presets) | Embedded desktop web browser surface |
| `ENABLE_DISC_MEDIA` | `OFF` (`ON` in presets) | Optical Audio CD, DVD, Blu-ray & PlayStation disc support |
| `ENABLE_LIBRETRO` | `OFF` (`ON` in presets) | Built-in libretro core host & downloader |
| `INTERFACE_FX_DEBUG` | `OFF` | UI graphics & font atlas debug overlays |
| `OPENXMB_APPLE_PREFIXES` | *(empty)* | Extra macOS dependency prefixes outside default Homebrew paths |

---

## Configuration

Settings and profiles live under the standard user config directory:

- **Linux:** `~/.config/openxmb` (or `$XDG_CONFIG_HOME/openxmb`)
- **macOS:** `~/Library/Application Support/OpenXMB`
- **Windows:** `%LOCALAPPDATA%\OpenXMB`

Set `OPENXMB_CONFIG` to target an explicit `config.json` file instead of the active profile. Optional API keys (such as `STEAM_WEB_API_KEY` for Steam Friends or `STEAMGRIDDB_API_KEY` for artwork) are read from environment variables and are never written into `config.json`.

---

## Roadmap

| Area | Status | Notes |
| --- | --- | --- |
| XMB Shell, Shaders & Themes | ✅ Implemented | Sony-inspired silk waves, glass icons, 16 Settings categories, 12 locales |
| Games, Emulators & In-Game XMB | ✅ Implemented | Steam, RPCS3, PCSX2, DuckStation, RetroArch, Gameboot, Trophies, Memory Cards |
| Music, Video, Photos & Discs | ✅ Implemented | Wave/Gaia/Canyon visualisers, FFmpeg video, PDF viewer, CD/DVD/BD detection |
| Friends, Chat & Rich Presence | ✅ Implemented | Steam Friends, Discord Rich Presence, Discord & Steam WebView voice/text chat |
| Remote Play | ✅ Implemented | Sunshine host pairing & `apps.json`, Moonlight client installer/streaming, Steam Remote Play |
| Auto-Updater | ✅ Implemented | Signed GitHub Releases, channels (`Default`/`Prerelease`), `zstd` delta patching |
| Handheld / OpenGL ES / Hardware Libretro | 🗓️ Planned | Deferred past Beta 4 (see [milestones.txt](milestones.txt)) |

---

## License & Acknowledgements

OpenXMB is distributed under the **GNU General Public License v3.0 (GPLv3)** — see [LICENSE](LICENSE).  
All original code is © 2025–2026 Syndromatic Ltd and contributors. AuroreEngine components adapted from **dreamrender** remain under the MPL 2.0 license.

OpenXMB builds upon and draws inspiration from great open-source projects:
- [**XMBShell**](https://github.com/JnCrMx/xmbshell) by JCM (foundational XMB architecture)
- [**dreamrender**](https://github.com/JnCrMx/dreamrender) (basis for AuroreEngine)
- [**RetroArch**](https://github.com/libretro/RetroArch) (libretro integration & conventions)
- SDL2, Vulkan, FFmpeg, FreeType, HarfBuzz, GLM, fmt, spdlog, libarchive, zstd, libcurl, nlohmann/json, pugixml, i18n-cpp, and argparse.
