# M88M - PC-8801 Series Emulator

<p align="center">
  <img src="assets/AppIcon.png" alt="M88M" width="128" height="128">
</p>

M88M is a modern, cross-platform port of the classic PC-8801 emulator **M88**, originally developed by **cisc**.

> **Maintenance mode:** This project is no longer under active development. Bug fixes and compatibility updates may still be made, but new features are not planned. Issues and pull requests may be reviewed slowly.

<p align="center">
  <img src="https://img.shields.io/badge/status-maintenance%20mode-yellow" alt="Maintenance Mode">
  <a href="https://github.com/bubio/M88M/releases/latest">
    <img src="https://img.shields.io/github/v/release/bubio/M88M" alt="Latest Release">
  </a>
  <a href="https://github.com/bubio/M88M/blob/main/LICENSE">
    <img src="https://img.shields.io/github/license/bubio/M88M" alt="License">
  </a>
  <a href="https://github.com/bubio/M88M/actions/workflows/build-windows.yml">
    <img src="https://github.com/bubio/M88M/actions/workflows/build-windows.yml/badge.svg" alt="Windows">
  </a>
  <a href="https://github.com/bubio/M88M/actions/workflows/build-macos.yml">
    <img src="https://github.com/bubio/M88M/actions/workflows/build-macos.yml/badge.svg" alt="macOS">
  </a>
  <a href="https://github.com/bubio/M88M/actions/workflows/build-linux.yml">
    <img src="https://github.com/bubio/M88M/actions/workflows/build-linux.yml/badge.svg" alt="Linux">
  </a>
  <a href="https://github.com/bubio/M88M/actions/workflows/build-rpi.yml">
    <img src="https://github.com/bubio/M88M/actions/workflows/build-rpi.yml/badge.svg" alt="Raspberry Pi OS">
  </a>
  <a href="https://github.com/bubio/M88M/actions/workflows/build-freebsd.yml">
    <img src="https://github.com/bubio/M88M/actions/workflows/build-freebsd.yml/badge.svg" alt="FreeBSD">
  </a>
  <a href="https://github.com/bubio/M88M/actions/workflows/build-haiku.yml">
    <img src="https://github.com/bubio/M88M/actions/workflows/build-haiku.yml/badge.svg" alt="haiku">
  </a>
  <a href="https://github.com/bubio/M88M/releases/latest">
    <img src="https://img.shields.io/github/downloads/bubio/M88M/total.svg" alt="Downloads">
  </a>
</p>

While the original M88 was tightly coupled with the Win32 API and DirectX, M88M leverages **raylib** and **raygui** for its frontend, making it natively compatible with **macOS (Intel/Apple Silicon)**, **Linux**, **FreeBSD**, **Haiku**, and **Windows** via a single CMake-based build system.

<p align="center"><img src="docs/Screenshot1.png" alt="Phantasie on M88M running on Ubuntu"></p>
<p align="center"><img src="docs/Screenshot2.png" alt="Phantasie II on M88M Settings running on Ubuntu"></p>
<p align="center"><img src="docs/Screenshot3.png" alt="Wizardry 4 on M88M running on FreeBSD"></p>
<p align="center"><img src="docs/Screenshot4.png" alt="Hydlide 3 on M88M running on Haiku"></p>

## Key Features

- **Cross-Platform:** Native support for macOS, Linux, FreeBSD, Haiku, and Windows.
- **Raylib Frontend:** Modern, lightweight hardware-accelerated rendering and audio.
- **Core Integrity:** Retains the highly accurate emulation core of the original M88 while replacing the platform-dependent layers.
- **Modern Build System:** Uses CMake for easy compilation with modern compilers (Clang, GCC, MSVC).
- **Dual-Threaded Architecture:** Separate threads for emulation and UI/rendering ensure smooth performance.
- **Enhanced UI:** Includes a built-in overlay for disk management, state management, and system configuration.

## Status

M88M is fully functional and supports a wide range of PC-8801 software.

**Working Features:**

- **N88-BASIC (V1/V2)** and compatible modes.
- **Soundboard II (OPNA)** emulation (FM, PSG, Rhythm, ADPCM) with a built-in volume mixer.
- **D88 Disk Support:** Mount/Unmount disks, disk image management, and "Recent Disks" history.
- **Playlist Support:** Supports `m3u` / `m3u8` playlists for disk image workflows.
- **State Management:** 10 save state slots with visual previews.
- **High-DPI Scaling:** Adjustable window scaling (1x, 2x, 3x) and fullscreen support.
- **Input:** Keyboard matrix emulation, Mouse, and Gamepad support.

## Download

Prebuilt binaries are available on the [**Releases**](https://github.com/bubio/M88M/releases/latest) page. Assets are named `m88m-<version>-<platform>-<arch>.<ext>`:

| Platform | `<platform>` token | Format | Architectures |
|----------|--------------------|--------|---------------|
| Windows | `windows` | `.zip` | `x64`, `x86`, `arm64` |
| macOS | `macos` | `.dmg` | `universal` (Intel + Apple Silicon) |
| Linux (portable) | `linux` | `.AppImage` | `x86_64`, `aarch64` |
| Linux (Debian / Ubuntu) | `linux` | `.deb` | `amd64`, `arm64`, `riscv64` |
| Linux (Fedora / RHEL / openSUSE) | `linux` | `.rpm` | `x86_64`, `aarch64` |
| Raspberry Pi OS | `raspios` | `.deb` | `arm64`, `armhf` |
| FreeBSD | `freebsd` | `.pkg` | `amd64` |
| Haiku | `haiku` | `.zip` | `x64` |

> Before running, you must supply the required ROM files — see [Prerequisites](#prerequisites). To build from source instead, see [Building](#building).
>
> **Raspberry Pi:** use the `raspios` build — install it with `sudo apt install ./m88m-<version>-raspios-<arch>.deb`. The `armhf` (32-bit) variant targets ARMv7 with NEON, so it requires a Raspberry Pi 2 / Zero 2 W or later.
>
> **Windows on ARM:** the OS ships no desktop OpenGL driver, which M88M (via raylib) requires. If M88M launches but no window appears, install the **"OpenCL, OpenGL, and Vulkan Compatibility Pack"** from the Microsoft Store and start it again.
>
> **Haiku:** the `.zip` contains the `m88m` executable and license files only. SDL2 must be installed on the system before running it, for example with `pkgman install libsdl2`. If the extracted `m88m` fails to launch with "Invalid Argument", it lost its execute permission during extraction — restore it with `chmod +x m88m`.

## Prerequisites

To run the emulator, you must provide the necessary PC-8801 ROM files. Place the following files in the `roms` directory:

- `N88.ROM` (or `N88.ROM` + `N88_0.ROM`, etc.)
- `DISK.ROM`
- `FONT.ROM`
- (Optional) `KANJI1.ROM`, `KANJI2.ROM`

### ROM Directory Locations

The emulator looks for ROMs in the following locations (in order):

1. Environment variable `M88M_ROM_DIR`
2. `roms/` subfolder in the same directory as the executable.
3. **Linux (including Raspberry Pi OS):** `~/.local/share/M88M/roms`
4. **macOS:** `~/Library/Application Support/M88M/roms`
5. **FreeBSD / NetBSD:** `~/.config/m88m/roms`
6. **Haiku:** `/boot/home/config/settings/m88m/roms`
7. **Windows:** `%APPDATA%\M88M\roms`

*Note: You must own the original hardware to legally use these ROM files.*

## Building

See [docs/BUILDING.md](docs/BUILDING.md) for build instructions for macOS, Linux, Raspberry Pi OS, FreeBSD, NetBSD, Haiku and Windows.

## Usage

- **F11 / Right Click:** Toggle the Main Menu / Settings overlay.
- **ESC:** Close sub-menus or the main overlay.
- **Drag & Drop:** Drop a `.d88` disk image or `m3u` / `m3u8` playlist onto the window to mount it to Drive 1&2.

## License

- The original **M88** core is copyright (C) **cisc**. Please refer to `docs/README.md` for the original license terms.
- New code, porting layers, and Raylib integration are provided under the **2-Clause BSD License**.
- `c86ctl.h` is provided under the **2-Clause BSD License**.
- The bundled fonts (`assets/NotoSansJP-Regular.ttf`, `assets/ChicagoKare-Regular.ttf`) are licensed under the **SIL Open Font License 1.1**. See [`assets/NOTICE.md`](assets/NOTICE.md) and [`assets/OFL.txt`](assets/OFL.txt) for details.

---

*This project is a fan-made port and is not affiliated with the original author cisc.*

