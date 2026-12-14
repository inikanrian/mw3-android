# Battlefield: Bad Company 2 — Android Static Recompilation & Lazy-JIT Port (`arm64-v8a`)

Clean-room Win32 x86-32 → ARM64 translation, DXVK9 (Direct3D 9 → Vulkan), DirectSound → AAudio, and Android launcher for **Battlefield: Bad Company 2** (2010, Frostbite 1.5, PC Win32).

*Deutsche Version: [README.de.md](README.de.md) · Hardware status: [port/RECOMP_STATUS.md](port/RECOMP_STATUS.md)*

## Screenshots (Real Hardware — Adreno 710, `DD-Turnip-Emu v1.6.0`, `1280×720` Lazy JIT)

| Operation Aurora — 3D Assault Boat (`42–51 FPS`) | Operation Aurora — 3D Beach Gameplay (`31–45 FPS`) |
|---|---|
| ![Operation Aurora 3D Boat](docs/images/gameplay-boat.jpg) | ![Operation Aurora 3D Beach](docs/images/gameplay-beach.jpg) |

| Main Menu (`1280×720`) | Launcher (`EN + DE`) | Settings (`DD-Turnip-Emu` & Gyro) |
|---|---|---|
| ![Main Menu](docs/images/main-menu.jpg) | ![Launcher](docs/images/launcher.jpg) | ![Settings](docs/images/settings.jpg) |

## Architecture (Dual-Mode)

- **Clean-Room Lazy-JIT APK (`./build.sh --lazy`)**: Ready-to-install prebuilt APK on [GitHub Releases](https://github.com/zwaetschge/battlefield-bc2-android/releases). Contains **zero** lifted game code, **zero** copyrighted game assets, and **zero** bundled GPL/Turnip binaries. Translates x86-32 → ARM64 on demand with Cranelift (`libacjit.a`) and caches compiled code persistently on device (`bfbc2jit-v1-*`).
- **Self-Build AOT APK (`./build.sh "/path/to/Battlefield Bad Company 2"`)**: Reproducible Docker build that cross-compiles all **93,173 / 93,173** functions from your own PC copy of `BFBC2Game.exe` ahead of time into a `BFBC2001` ARM64 bundle (`bfbc2-aot`, ~6.4 s on desktop CPU) with seamless Lazy-JIT fallback.

## Features

- **In-RAM SteamStub v2.1 Support**: Never modifies your PC executable on disk; transparently unpacks SteamStub v2.1 `.bind` payloads in guest RAM (and leaves DRM-free copies untouched).
- **Direct3D 9 → DXVK Native → Vulkan**: Runs Frostbite 1.5 natively in Direct3D 9 mode (`DxVersion=9`, `VK_PRESENT_MODE_FIFO_KHR` default for smooth Android `SurfaceFlinger` presentation), with first-class **4:3 / 16:10 / 3:2 / 31:27 / 16:9 / Ultrawide** support (dynamic aspect-aware resolutions `540p | 720p | 900p | 1080p | Native` + `Auto (Device) | 4:3 | 16:10 | 16:9 | Stretch` selector, distortion-free centered letterbox/pillarbox, and 1:1 touch mapping), on-demand `Droid-Deck/Drivers` (`DD-Turnip-Emu` + SHA-256 verification) 1-tap downloader/updater on Adreno 6xx/7xx/8xx, Custom Vulkan Driver SAF `.zip`/`.so` import, `.vk_boot_pending` crash-guard fallback, and System Vulkan on Mali/Immortalis/Xclipse.
- **DirectSound → AAudio**: 48 kHz stereo float AAudio mixer with automatic route/disconnect recovery and low-latency fallback.
- **Controls & Gyro Aiming**: Physical/Bluetooth controller support (XInput slot 0), auto-hidden on-screen FPS TouchPad with 1:1 menu tap-through, and orientation-aware **Gyro Aiming** (`Off | While Aiming (L2/LT) | Always On`, sensitivity, Y-invert).
- **Launcher & Diagnostics**: English + German UI (`res/values/strings.xml`, `res/values-de/strings.xml`), Plum Productions branding, Folder / ZIP / ZIP64 / SD-card import (`getExternalFilesDirs`) with fail-fast validation, accessible saves (`Android/media/ch.plum.bfbc2/saves/`), Clear Cache, and 1-Tap Copy Log / Export Log for GitHub.

## Quick Start

1. Install `BattlefieldBC2-Android-0.1.0-lazy.apk` from [GitHub Releases](https://github.com/zwaetschge/battlefield-bc2-android/releases).
2. Open the launcher and import your own PC **Battlefield: Bad Company 2** folder or `.zip` archive (needs `BFBC2Game.exe`, `dist/`, `Package/`, `Output/`).
3. On Adreno 6xx/7xx/8xx devices, open **Settings** and tap **Download DD-Turnip-Emu (Droid-Deck)** once (verified via SHA-256).
4. Tap **Play**!

## Building From Source

Requires Docker (or Android NDK `27.3.13750724`, SDK 35, CMake `3.31.6`, Rust `aarch64-linux-android`):

```bash
# Clean-room Lazy-JIT APK (no game files required)
./build.sh --lazy

# Self-Build AOT APK (requires your own PC copy for maximum CPU performance)
./build.sh "/path/to/Battlefield Bad Company 2"
```

Outputs are written to `out/BattlefieldBC2-Android-<version>-{lazy,aot}.apk` and `out/SHA256SUMS.txt` (16-KiB aligned, v2+v3 signed, `--v4-signing-enabled false`).

## Legal

This project contains **no copyrighted game files, assets, or lifted game code**. You must supply your own legally owned copy of the game. See [LICENSE](LICENSE) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
