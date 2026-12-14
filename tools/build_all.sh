#!/bin/sh
# Build the Self-Build AOT Android APK for Battlefield: Bad Company 2 (precompiled ARM64 AOT + Lazy-JIT fallback)
# from your own PC copy (folder, ZIP, or BFBC2Game.exe):
#   tools/build_all.sh <game folder | ZIP | BFBC2Game.exe>
# Normally run through `./build.sh "/path/to/Battlefield Bad Company 2"`.
# Everything derived from the game (work/, AOT bundle, .so, APK) stays local (.gitignore).
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
SRC=${1:?usage: tools/build_all.sh <game folder, ZIP, or BFBC2Game.exe>}
SDK=${ANDROID_SDK:-/sdk}
NDK="$SDK/ndk/27.3.13750724"
CMAKE="$SDK/cmake/3.31.6/bin/cmake"
NINJA="$SDK/cmake/3.31.6/bin/ninja"
PY=${PY:-python3}
JOBS=${JOBS:-$(nproc 2>/dev/null || echo 8)}
step() { echo; echo "=== $(date +%H:%M:%S) $*"; }

step "1/6 locating BFBC2Game.exe from $SRC"
rm -rf work/aot-src
mkdir -p work/aot-src work/aot out
EXE_PATH=$("$PY" - "$SRC" "$ROOT/work/aot-src/BFBC2Game.exe" <<'PYEOF'
import os, shutil, sys, zipfile
src, dst = sys.argv[1], sys.argv[2]
if os.path.isfile(src) and src.lower().endswith(".exe"):
    shutil.copyfile(src, dst)
elif os.path.isdir(src):
    hit = None
    for root, _, files in os.walk(src):
        if os.path.relpath(root, src).count(os.sep) > 2:
            continue
        for f in files:
            if f.lower() == "bfbc2game.exe":
                hit = os.path.join(root, f)
                break
        if hit: break
    if not hit:
        sys.exit(f"BFBC2Game.exe not found in {src}")
    shutil.copyfile(hit, dst)
elif zipfile.is_zipfile(src):
    with zipfile.ZipFile(src) as z:
        hit = next((m for m in z.infolist() if os.path.basename(m.filename.replace("\\", "/")).lower() == "bfbc2game.exe"), None)
        if not hit:
            sys.exit(f"BFBC2Game.exe not found in ZIP {src}")
        with z.open(hit) as i, open(dst, "wb") as o:
            shutil.copyfileobj(i, o)
else:
    sys.exit(f"{src}: expected a game folder, ZIP archive, or BFBC2Game.exe")
print(dst)
PYEOF
)
ls -lh "$EXE_PATH"

step "2/6 third-party sources & DXVK (Direct3D 9 -> Vulkan)"
git config --global --add safe.directory "*" >/dev/null 2>&1 || true
sh tools/fetch_deps.sh
if [ ! -f work/dxvk9-source/meson.build ] || [ ! -f work/dxvk9-source/d3d9_shaders.h ]; then
  $PY gfx/dxvk9/prepare.py third_party/dxvk-native work/dxvk9-source
  $PY gfx/dxvk9/shaders.py work/dxvk9-source
fi

step "3/6 building Cranelift ARM64 runtime library (libacjit.a) & host AOT compiler (bfbc2-aot)"
export CARGO_HOME="${CARGO_HOME:-$ROOT/work/cargo}"
export CARGO_TARGET_DIR="$ROOT/work/jit-target"
export CC_aarch64_linux_android="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android29-clang"
export AR_aarch64_linux_android="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-ar"
export CARGO_TARGET_AARCH64_LINUX_ANDROID_LINKER="$CC_aarch64_linux_android"
(cd "$ROOT/jit" && cargo build --release --target aarch64-linux-android --lib)
(cd "$ROOT/jit" && cargo build --release --bin bfbc2-aot)
JIT_LIB="$CARGO_TARGET_DIR/aarch64-linux-android/release/libacjit.a"
AOT_BIN="$CARGO_TARGET_DIR/release/bfbc2-aot"

step "4/6 AOT cross-compiling BFBC2Game.exe -> ARM64 bundle ($JOBS threads)"
AOT_BUNDLE="$ROOT/work/aot/bfbc2_aot_arm64.bin"
"$AOT_BIN" "$EXE_PATH" "$AOT_BUNDLE" --target aarch64 --jobs "$JOBS"

step "5/6 compiling libbfbc2recomp.so (ARM64 AOT + Lazy-JIT fallback, no bundled Turnip)"
BD="$ROOT/work/build-android-aot"
$CMAKE -S "$ROOT/android/native" -B "$BD" -G Ninja \
  -DCMAKE_MAKE_PROGRAM="$NINJA" \
  -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a \
  -DANDROID_PLATFORM=android-29 \
  -DANDROID_STL=c++_static \
  -DCMAKE_BUILD_TYPE=Release \
  -DAC_LAZY_JIT=ON \
  -DAC_JIT_LIB="$JIT_LIB" \
  -DAC_AOT_BUNDLE="$AOT_BUNDLE" \
  -DDXVK_SOURCE="$ROOT/work/dxvk9-source"
$NINJA -C "$BD" -j "$JOBS" bfbc2recomp
rm -rf "$ROOT/android/app/src/main/jniLibs/arm64-v8a"
mkdir -p "$ROOT/android/app/src/main/jniLibs/arm64-v8a"
"$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip" --strip-unneeded \
  -o "$ROOT/android/app/src/main/jniLibs/arm64-v8a/libbfbc2recomp.so" \
  "$BD/libbfbc2recomp.so"
if [ -d "$BD/adrenotools" ]; then
  $NINJA -C "$BD" -j "$JOBS" main_hook file_redirect_hook gsl_alloc_hook hook_impl
  for h in libmain_hook.so libfile_redirect_hook.so libgsl_alloc_hook.so libhook_impl.so; do
    HSRC=$(find "$BD/adrenotools" -name "$h" | head -n1)
    [ -n "$HSRC" ] && "$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip" --strip-unneeded \
      -o "$ROOT/android/app/src/main/jniLibs/arm64-v8a/$h" "$HSRC"
  done
fi
ls -lh "$ROOT/android/app/src/main/jniLibs/arm64-v8a/"

step "6/6 APK + v2/v3 signing (16-KiB aligned, v4 disabled) + SHA-256"
echo "sdk.dir=$SDK" > android/local.properties
export GRADLE_USER_HOME="$ROOT/work/gradle" ANDROID_USER_HOME="$ROOT/work/android-user"
rm -rf android/app/build/outputs/apk android/app/build/intermediates/apk android/app/build/intermediates/incremental/packageDebug
(cd android && sh ./gradlew --no-daemon -q assembleDebug)
VER=$(sed -n 's/.*versionName = "\(.*\)".*/\1/p' android/app/build.gradle.kts)
APK="out/BattlefieldBC2-Android-$VER-aot.apk"
cp android/app/build/outputs/apk/debug/app-debug.apk "$APK"
KS="$ROOT/work/release.keystore"
if [ ! -f "$KS" ]; then
  keytool -genkeypair -v -keystore "$KS" -storepass bfbc2android -keypass bfbc2android \
    -alias bfbc2android -keyalg RSA -keysize 2048 -validity 10000 \
    -dname "CN=Battlefield BC2 Android Port, OU=Community, O=OpenSource, L=Zurich, C=CH" >/dev/null 2>&1
fi
"$SDK/build-tools/35.0.0/zipalign" -f -P 16 4 "$APK" "${APK}.aligned"
mv "${APK}.aligned" "$APK"
"$SDK/build-tools/35.0.0/apksigner" sign \
  --ks "$KS" \
  --ks-pass pass:bfbc2android \
  --ks-key-alias bfbc2android \
  --key-pass pass:bfbc2android \
  --min-sdk-version 24 \
  --v1-signing-enabled false \
  --v2-signing-enabled true \
  --v3-signing-enabled true \
  --v4-signing-enabled false \
  "$APK"
rm -f "${APK}.idsig"
"$SDK/build-tools/35.0.0/zipalign" -c -P 16 4 "$APK"
"$SDK/build-tools/35.0.0/apksigner" verify --min-sdk-version 24 --verbose "$APK" | grep -E "Verified using"
(cd out && sha256sum *.apk > SHA256SUMS.txt)
ls -lh "$APK" out/SHA256SUMS.txt
cat out/SHA256SUMS.txt
