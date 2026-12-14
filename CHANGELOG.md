# Changelog

## v0.1.1 — First-Class 4:3 / 16:10 / 31:27 / Ultrawide Aspect Ratio & Dynamic Resolution Support

- **Aspect Ratio Selector (EN + DE):** Added `Auto (Device) | 4:3 | 16:10 | 16:9 | Stretch` (`Seitenverhältnis: Auto (Gerät) | 4:3 | 16:10 | 16:9 | Strecken`, default `Auto`) alongside `540p | 720p | 900p | 1080p | Native`.
- **Dynamic Aspect-Aware Resolutions:** Removed hardcoded 16:9 resolution tables; every tier now computes width dynamically from the active target aspect ratio (e.g. `4:3` → `960×720` / `720×540` / `1200×900`, `16:10` → `1152×720`, `31:27` → `826×720`).
- **Full DXVK9 Mode Enumeration:** Exposed the exact dynamic `renderW×renderH` + native display resolution plus standard `4:3`, `16:10`, `3:2`, and `16:9` modes in `android_wsi.cpp` so Frostbite 1.5 accepts arbitrary handheld aspects natively.
- **Distortion-Free Letterbox/Pillarbox & 1:1 Touch Mapping:** Centered `SurfaceView` with `Gravity.CENTER` + black letterbox/pillarbox bars (except in `Stretch` mode), synced `SurfaceHolder.setFixedSize` + `OnLayoutChangeListener`, mapped `TouchPad` taps relative to `SurfaceView` bounds, and synced `user32` client size on `IDirect3DDevice9::Reset`.

## v0.1.0 — Initial Clean-Room Android Port (`arm64-v8a`)

- **Dual-Mode Architecture:** Prebuilt 100% clean-room **Lazy-JIT APK** (`libacjit.a`, persistent `bfbc2jit-v1-*` cache) + reproducible **Self-Build AOT** cross-compiler (`bfbc2-aot`, `93,173 / 93,173` functions compiled cleanly to ARM64 `BFBC2001`).
- **In-RAM SteamStub v2.1 Unpacker:** Clean-room FIPS-197 AES-256-CBC `.bind` unpacker in guest RAM; never modifies files on disk and leaves DRM-free executables untouched.
- **Win32 / Frostbite 1.5 Runtime:** 696 / 696 EXE imports bound (`MSVCR80`/`MSVCP80`, `D3DX9_42` including `ID3DXConstantTable::Set*`, `D3DXFloat16To32Array`/`32To16Array`, `DSOUND.dll!#9`, 1-frame clean `Bink` skip, Windows-compliant cross-thread `LeaveCriticalSection`, lock-safe `WSAWaitForMultipleEvents`, automatic `DxVersion=9` `settings.ini` sync).
- **Direct3D 9 → DXVK Native → Vulkan:** Standard 16:9 mode snapping (`540p`/`720p`/`900p`/`1080p`) for 1:1 touch/mouse alignment, `VK_PRESENT_MODE_FIFO_KHR` default for smooth Android `SurfaceFlinger` presentation, on-demand `Droid-Deck/Drivers` (`DD-Turnip-Emu` + SHA-256 verification) 1-tap downloader/updater, Custom Vulkan Driver SAF import, `.vk_boot_pending` crash-guard fallback, and zero bundled Turnip `.so` in `jniLibs/`.
- **Launcher, Audio & Controls:** Bilingual EN + DE UI, Plum Productions branding, Folder/ZIP/ZIP64/SD-card import, accessible saves (`Android/media/ch.plum.bfbc2/saves/`), 48 kHz DirectSound → AAudio mixer, physical controller + auto-hiding FPS TouchPad with menu pass-through, orientation-aware Gyro Aiming, and 1-Tap Copy Log / Export Log for GitHub.
- **Verified on Real Hardware:** ALLDOCUBE `iPlay60 mini Turbo` (Adreno 710, `DD-Turnip-Emu v1.6.0 / Mesa 27.0.0-devel`, `1280×720` Lazy JIT) — 30–57 FPS menu, 31–51 FPS live 3D *Operation Aurora* campaign, live 48 kHz audio, checkpoint saving, background/resume, and clean restart.
