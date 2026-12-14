# Battlefield: Bad Company 2 — Port Status (`v0.1.0`)

## Summary

| Item | Status |
|---|---|
| Target binary | `BFBC2Game.exe` (Win32 x86-32, Frostbite 1.5, Direct3D 9) |
| Clean-Room Lazy JIT APK | **Built & verified** (`out/BattlefieldBC2-Android-0.1.0-lazy.apk`, 13 MB, `0` lifted symbols, `0` bundled Turnip, 16-KiB aligned, v2+v3 signed) |
| Self-Build AOT Cross-Compiler | **Verified** (`bfbc2-aot`: `93,173 / 93,173` functions compiled to ARM64 in `6.4 s`, `0` decode skips, `0` compile skips, `0` panics, `131.9 MiB` `BFBC2001` bundle) |
| SteamStub v2.1 Support | **Verified** (clean-room in-RAM AES-256-CBC unpacker; never modifies files on disk; DRM-free copies untouched) |
| Win32 / CRT / D3DX9 / Bink Shims | **696 / 696 EXE imports bound (`0` missing)** |
| Clean-Tree Audit | **PASS** (`tools/audit_clean_tree.py`) |

## Real Hardware Verification

- **Device:** ALLDOCUBE `iPlay60 mini Turbo` (Snapdragon 6 Gen 1 / Adreno 710, Android 14 / SDK 34, `1920×1200`)
- **Mode:** Clean-Room Lazy JIT (`BattlefieldBC2-Android-0.1.0-lazy.apk`, `bfbc2jit-v1-*` on-device cache)
- **Vulkan Driver:** On-demand `DD-Turnip-Emu v1.6.0` (`Mesa 27.0.0-devel git-dbfb907dbf`, Vulkan `1.4.370`) downloaded via 1-tap launcher updater from `Droid-Deck/Drivers` with SHA-256 verification; `.vk_boot_pending` crash-guard cleared on first `Present()`
- **Graphics:** Direct3D 9 (`DxVersion=9`) via DXVK Native (`1280×720`, `Medium` preset, `VK_PRESENT_MODE_FIFO_KHR` default)
- **Measured Performance (`1280×720`, Lazy JIT):**
  - Main Menu: **30–57 FPS** (`Present 0.2–0.4 ms`)
  - *Operation Aurora* 3D Assault Boat & Beach Landing: **31–51 FPS** (`Present 0.2–4.7 ms`, zero visual glitches, volumetric searchlights, ocean spray, squad models, dynamic foliage, checkpoint `SAVING` verified)
- **Audio:** DirectSound → AAudio 48 kHz stereo float live output verified (`mix peak 0.052–0.220`)
- **Input & Lifecycle:**
  - 1:1 touch-to-mouse menu pass-through verified (`SINGLEPLAYER → NEW CAMPAIGN → START`), TouchPad overlay toggle & auto-hide on physical controller, orientation-aware Gyro Aiming (`Off | While Aiming (L2/LT) | Always On`, sensitivity, Y-invert)
  - Background (`Home`) → Foreground Resume swapchain recreation verified in live 3D campaign
  - Clean quit & relaunch verified without Force-Stop

## Verified Real-Device Screenshots

| Launcher (`Plum Productions`) | Settings (`DD-Turnip-Emu` & Gyro) |
|---|---|
| ![Launcher](../docs/images/launcher.jpg) | ![Settings](../docs/images/settings.jpg) |

| Main Menu (`1280×720`) | Operation Aurora — 3D Assault Boat | Operation Aurora — 3D Beach Gameplay |
|---|---|---|
| ![Main Menu](../docs/images/main-menu.jpg) | ![3D Assault Boat](../docs/images/gameplay-boat.jpg) | ![3D Beach Gameplay](../docs/images/gameplay-beach.jpg) |
