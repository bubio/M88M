# Building M88M

## macOS

### Dependencies

[Homebrew](https://brew.sh/) and Xcode Command Line Tools are required.

```bash
xcode-select --install
```

Install cmake via Homebrew:

```bash
brew install cmake
```

### Build

```bash
git clone https://github.com/bubio/M88M.git
cd M88M
bash scripts/build_macos.sh
```

To build a Universal Binary (Intel + Apple Silicon):

```bash
MACOS_UNIVERSAL=1 bash scripts/build_macos.sh
```

The app bundle will be generated at `./build/M88M.app`.

---

## Linux

### Dependencies

**Arch-based (CachyOS, Manjaro, etc. / pacman):**

```bash
sudo pacman -S --needed base-devel cmake git libx11 libxcursor libxinerama libxrandr libxi mesa alsa-lib gtk3
```

**Fedora / RHEL-based (dnf):**

```bash
sudo dnf install -y gcc-c++ make cmake git libX11-devel libXcursor-devel libXinerama-devel libXrandr-devel libXi-devel mesa-libGL-devel alsa-lib-devel gtk3-devel
```

**openSUSE (zypper):**

```bash
sudo zypper install -t pattern devel_basis
sudo zypper install cmake git libX11-devel libXcursor-devel libXinerama-devel libXrandr-devel libXi-devel Mesa-libGL-devel alsa-devel gtk3-devel
```

**Debian-based (Ubuntu, etc. / apt):**

```bash
sudo apt-get install build-essential cmake git libasound2-dev libx11-dev libxcursor-dev libxinerama-dev libxrandr-dev libxi-dev libgl1-mesa-dev libgtk-3-dev
```

### Build

```bash
git clone https://github.com/bubio/M88M.git
cd M88M
bash scripts/build_linux.sh
```

The executable will be generated at `./build/m88m`.

---

## Raspberry Pi OS

Raspberry Pi OS is Debian-based, so you can build natively on the Pi. The Pi's GPU only supports OpenGL ES, so pass `-DM88M_RASPIOS=ON` to build raylib for GLES 2.0 (otherwise the window fails to open with `GLXBadFBConfig`).

### Dependencies

```bash
sudo apt-get install build-essential cmake git libasound2-dev libx11-dev libxcursor-dev libxinerama-dev libxrandr-dev libxi-dev libgl1-mesa-dev libegl1-mesa-dev libgles2-mesa-dev libgtk-3-dev
```

### Build

```bash
git clone https://github.com/bubio/M88M.git
cd M88M
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DM88M_RASPIOS=ON
cmake --build build -j"$(nproc)"
```

The executable will be generated at `./build/m88m`. On a 32-bit OS, `-DM88M_RASPIOS=ON` produces an ARMv7 + NEON build, which requires a Raspberry Pi 2 / Zero 2 W or later.

---

## FreeBSD

### Dependencies

```bash
sudo pkg install cmake git pkgconf ca_root_nss libiconv libX11 libXcursor libXinerama libXrandr libXi mesa-libs gtk3
```

### Build

```bash
git clone https://github.com/bubio/M88M.git
cd M88M
sh scripts/build_freebsd.sh
```

The executable will be generated at `./build/m88m`.

To build a FreeBSD pkg:

```bash
sh scripts/build_freebsd_pkg.sh
```

---

## NetBSD

No NetBSD release package is provided. The build is checked in CI on
NetBSD 10.1 (amd64); other versions are untested.

### Dependencies

The native X11 sets (`xbase` and `xcomp`) must be installed. They are part of a
standard installation; if you skipped them, add them with `sysinst` or unpack
them from the release `sets` directory into `/`.

```sh
pkgin install cmake git pkgconf gtk3+
```

### Build

```sh
git clone https://github.com/bubio/M88M.git
cd M88M
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build -j"$(sysctl -n hw.ncpu)"
```

The executable will be generated at `./build/m88m`.

---

## Haiku

### Dependencies

```bash
pkgman install cmake git pkgconfig libsdl2_devel libiconv_devel
```

M88M builds raylib 6.2 from source on Haiku and links it against the SDL2
package from HaikuPorts. The raylib source build uses its SDL backend because
the CI image has no X11. R1/beta6 or later is required — HaikuPorts no longer
serves the r1beta5 branch. If `libiconv_devel` is unavailable, try the build
anyway; Haiku may provide iconv through the base system in your image.

### Build

```bash
git clone https://github.com/bubio/M88M.git
cd M88M
sh scripts/build_haiku.sh
```

The executable will be generated at `./build/m88m`.

---

## Windows

### Dependencies

**Visual Studio 2022 (or later)** with the C++ desktop workload, and **CMake**, are required.

### Build

Run the PowerShell build script (CMake auto-detects the installed Visual Studio generator):

```powershell
git clone https://github.com/bubio/M88M.git
cd M88M
./scripts/build_win.ps1 -Architecture x64
```

`-Architecture` accepts `x64` (default), `Win32` (32-bit x86), or `ARM64`. The executable will be generated at `.\build\RelWithDebInfo\m88m.exe`.
