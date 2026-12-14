# Battlefield: Bad Company 2 — Android-Port (Statische Rekompilierung & Lazy JIT, `arm64-v8a`)

Clean-Room-Portierung von **Battlefield: Bad Company 2** (2010, Frostbite 1.5, PC Win32 x86-32) für Android `arm64-v8a` mit Cranelift-Übersetzung, DXVK9 (Direct3D 9 → Vulkan), DirectSound → AAudio und zweisprachigem Launcher.

*English version: [README.md](README.md) · Hardware-Status: [port/RECOMP_STATUS.md](port/RECOMP_STATUS.md)*

## Screenshots (Echte Hardware — Adreno 710, `DD-Turnip-Emu v1.6.0`, `1280×720` Lazy JIT)

| Operation Aurora — 3D-Sturmboot (`42–51 FPS`) | Operation Aurora — 3D-Strand-Gameplay (`31–45 FPS`) |
|---|---|
| ![Operation Aurora 3D-Sturmboot](docs/images/gameplay-boat.jpg) | ![Operation Aurora 3D-Strand](docs/images/gameplay-beach.jpg) |

| Hauptmenü (`1280×720`) | Launcher (`DE + EN`) | Einstellungen (`DD-Turnip-Emu` & Gyro) |
|---|---|---|
| ![Hauptmenü](docs/images/main-menu.jpg) | ![Launcher](docs/images/launcher.jpg) | ![Einstellungen](docs/images/settings.jpg) |

## Architektur (Dual-Mode)

- **Clean-Room Lazy-JIT APK (`./build.sh --lazy`)**: Installationsfertige APK unter [GitHub Releases](https://github.com/zwaetschge/battlefield-bc2-android/releases). Enthält **keinen** gelifteten Spielcode, **keine** urheberrechtlich geschützten Spielassets und **keine** gebündelten GPL-/Turnip-Treiber. Übersetzt x86-32 → ARM64 direkt auf dem Gerät mit Cranelift (`libacjit.a`) und cacht den Code persistent (`bfbc2jit-v1-*`).
- **Self-Build AOT APK (`./build.sh "/pfad/zu/Battlefield Bad Company 2"`)**: Reproduzierbarer Docker-Build, der alle **93.173 / 93.173** Funktionen aus deiner eigenen PC-Kopie von `BFBC2Game.exe` vorab in ein ARM64-AOT-Bundle (`BFBC2001` via `bfbc2-aot`, ~6,4 s) kompiliert — mit nahtlosem Lazy-JIT-Fallback.

## Funktionen

- **In-RAM SteamStub-v2.1-Unterstützung**: Verändert deine originale `BFBC2Game.exe` auf dem Datenträger nie; entpackt SteamStub-v2.1-Wrapper transparent im Gast-RAM (DRM-freie Versionen laufen unverändert).
- **Direct3D 9 → DXVK Native → Vulkan**: Startet Frostbite 1.5 direkt im Direct3D-9-Modus (`DxVersion=9`, `VK_PRESENT_MODE_FIFO_KHR`-Standard für ruckelfreie Android-`SurfaceFlinger`-Ausgabe) mit erstklassiger **4:3 / 16:10 / 3:2 / 31:27 / 16:9 / Ultrawide**-Unterstützung (dynamische Auflösungen `540p | 720p | 900p | 1080p | Nativ` + `Auto (Gerät) | 4:3 | 16:10 | 16:9 | Strecken`, verzerrungsfreies zentriertes Letterbox/Pillarbox & 1:1-Touch), 1-Tap-Downloader/Updater für `Droid-Deck/Drivers` (`DD-Turnip-Emu` + SHA-256-Prüfung) auf Adreno 6xx/7xx/8xx, Custom-Vulkan-Treiber-Import (`.zip`/`.so` via SAF), `.vk_boot_pending`-Crash-Guard und System-Vulkan auf Mali/Immortalis/Xclipse.
- **DirectSound → AAudio**: 48-kHz-Stereo-Float-Mixer mit automatischem Reopen bei Routenwechsel.
- **Steuerung & Gyro-Zielen**: Physische/Bluetooth-Controller (XInput Slot 0), automatisch ausgeblendetes FPS-TouchPad mit 1:1-Menü-Tap-Through und orientierungsabhängiges **Gyro-Zielen** (`Aus | Beim Zielen (L2/LT) | Immer an`, Empfindlichkeit, Y-Invertierung).
- **Launcher & Diagnose**: Deutsch & Englisch, Plum-Productions-Branding, Ordner-/ZIP-/ZIP64-/SD-Karten-Import (`getExternalFilesDirs`) mit Fail-Fast-Prüfung, zugängliche Spielstände (`Android/media/ch.plum.bfbc2/saves/`), Cache leeren sowie 1-Tap-Log-Kopie & Log-Export für GitHub.

## Schnellstart

1. `BattlefieldBC2-Android-0.1.0-lazy.apk` aus den [GitHub Releases](https://github.com/zwaetschge/battlefield-bc2-android/releases) installieren.
2. Launcher öffnen und deinen eigenen PC-Ordner **Battlefield: Bad Company 2** oder ein `.zip`-Archiv importieren (`BFBC2Game.exe`, `dist/`, `Package/`, `Output/`).
3. Auf Adreno-6xx/7xx/8xx-Geräten unter **Einstellungen** einmalig **DD-Turnip-Emu laden (Droid-Deck)** antippen (inkl. SHA-256-Prüfung).
4. **Spielen** antippen!

## Selbst bauen

Erfordert Docker (oder Android NDK `27.3.13750724`, SDK 35, CMake `3.31.6`, Rust `aarch64-linux-android`):

```bash
# Clean-Room Lazy-JIT APK (keine Spieldateien nötig)
./build.sh --lazy

# Self-Build AOT APK (benötigt deine eigene PC-Kopie für maximale CPU-Leistung)
./build.sh "/pfad/zu/Battlefield Bad Company 2"
```

Ausgaben landen in `out/BattlefieldBC2-Android-<version>-{lazy,aot}.apk` und `out/SHA256SUMS.txt` (16-KiB-aligned, v2+v3-signiert, `--v4-signing-enabled false`).

## Rechtliches

Dieses Repository enthält **keine Spieldateien, keine Spielassets und keinen gelifteten Spielcode**. Zum Spielen wird eine eigene legal erworbene PC-Kopie benötigt. Siehe [LICENSE](LICENSE) und [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
