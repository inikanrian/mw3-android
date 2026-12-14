#!/bin/sh
# Build the 100% clean-room Battlefield: Bad Company 2 Lazy JIT Android APK (ZERO copyrighted game files required).
# Produces:
#   out/BattlefieldBC2-Android-<version>-lazy.apk
#   out/SHA256SUMS.txt
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd); cd "$ROOT"
PY=${PY:-python3}
SDK=${ANDROID_SDK:-/sdk}
NDK=${ANDROID_NDK:-$SDK/ndk/27.3.13750724}
CMAKE=${CMAKE:-$SDK/cmake/3.31.6/bin/cmake}
NINJA=${NINJA:-$SDK/cmake/3.31.6/bin/ninja}
JOBS=${JOBS:-$(nproc)}
step() { echo; echo "=== $(date +%H:%M:%S) $*"; }

mkdir -p work out
step "1/5 clean-tree audit & third-party sources (DXVK + pcrecomp runtime headers + libadrenotools)"
$PY tools/audit_clean_tree.py
sh tools/fetch_deps.sh

step "2/5 DXVK (Direct3D 9 -> Vulkan) for Android"
git config --global --add safe.directory "*" >/dev/null 2>&1 || true
if [ ! -f work/dxvk9-source/meson.build ] || [ ! -f work/dxvk9-source/d3d9_shaders.h ]; then
  $PY gfx/dxvk9/prepare.py third_party/dxvk-native work/dxvk9-source
  $PY gfx/dxvk9/shaders.py work/dxvk9-source
fi

step "3/5 Rust clean-room x86-32 -> ARM64 Cranelift Lazy JIT (libacjit.a)"
export CARGO_HOME="${CARGO_HOME:-$ROOT/work/cargo}"
export CARGO_TARGET_DIR="$ROOT/work/jit-target"
export CC_aarch64_linux_android="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android29-clang"
export AR_aarch64_linux_android="$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-ar"
export CARGO_TARGET_AARCH64_LINUX_ANDROID_LINKER="$CC_aarch64_linux_android"
(cd "$ROOT/jit" && cargo build --release --target aarch64-linux-android --lib)
JIT_LIB="$CARGO_TARGET_DIR/aarch64-linux-android/release/libacjit.a"

step "4/5 compiling clean-room libbfbc2recomp.so (AC_LAZY_JIT=ON, zero generated C, no bundled Turnip)"
BD="$ROOT/work/build-android-lazy"
$CMAKE -S "$ROOT/android/native" -B "$BD" -G Ninja \
  -DCMAKE_MAKE_PROGRAM="$NINJA" \
  -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a \
  -DANDROID_PLATFORM=android-29 \
  -DANDROID_STL=c++_static \
  -DCMAKE_BUILD_TYPE=Release \
  -DAC_LAZY_JIT=ON \
  -DAC_JIT_LIB="$JIT_LIB" \
  -DAC_AOT_BUNDLE="" \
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
    SRC=$(find "$BD/adrenotools" -name "$h" | head -n1)
    [ -n "$SRC" ] && "$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip" --strip-unneeded \
      -o "$ROOT/android/app/src/main/jniLibs/arm64-v8a/$h" "$SRC"
  done
fi
# Never bundle libvulkan_turnip.so inside jniLibs/; Turnip is fetched on demand in the launcher.
ls -lh "$ROOT/android/app/src/main/jniLibs/arm64-v8a/"

step "5/5 APK + v2/v3 signing (16-KiB aligned, v4 disabled) + SHA-256"
echo "sdk.dir=$SDK" > android/local.properties
export GRADLE_USER_HOME="$ROOT/work/gradle" ANDROID_USER_HOME="$ROOT/work/android-user"
rm -rf android/app/build/outputs/apk android/app/build/intermediates/apk android/app/build/intermediates/incremental/packageDebug
(cd android && sh ./gradlew --no-daemon -q assembleDebug)
VER=$(sed -n 's/.*versionName = "\(.*\)".*/\1/p' android/app/build.gradle.kts)
APK="out/BattlefieldBC2-Android-$VER-lazy.apk"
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
