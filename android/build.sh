#!/bin/sh
set -eu
# Tesseract 5.5.0 (Apache-2.0), Leptonica 1.85.0 (BSD-2-Clause),
# tessdata_fast 4.1.0 English LSTM model (Apache-2.0). No network at runtime.
root=$(CDPATH= cd -- "$(dirname "$0")/../../.." && pwd)
cache=${XDG_CACHE_HOME:-$HOME/.cache}/ziran/android-ocr
deps=${ZIRAN_ANDROID_DEPS:-$root/build/android-deps}
case "$deps" in /*) ;; *) deps=$root/$deps ;; esac
sdk=${ANDROID_SDK_ROOT:-${ANDROID_HOME:-$HOME/Android/Sdk}}
ndk=${ANDROID_NDK_HOME:-$(ls -d "$sdk"/ndk/* | sort -V | tail -1)}
ndk=$(realpath "$ndk")
tools=$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin
mkdir -p "$cache"
fetch() {
  if [ ! -f "$cache/$1" ]; then
    curl -fL --retry 2 -o "$cache/$1.download" "$2"
    mv "$cache/$1.download" "$cache/$1"
  fi
  printf '%s  %s\n' "$3" "$cache/$1" | sha256sum -c -
}
fetch tesseract.tar.gz https://codeload.github.com/tesseract-ocr/tesseract/tar.gz/refs/tags/5.5.0 f2fb34ca035b6d087a42875a35a7a5c4155fa9979c6132365b1e5a28ebc3fc11
fetch leptonica.tar.gz https://codeload.github.com/DanBloomberg/leptonica/tar.gz/refs/tags/1.85.0 c01376bce0379d4ea4bc2ec5d5cbddaa49e2f06f88242619ab8c059e21adf233
fetch eng.traineddata https://raw.githubusercontent.com/tesseract-ocr/tessdata_fast/4.1.0/eng.traineddata 7d4322bd2a7749724879683fc3912cb542f19906c83bcc1a52132556427170b2
test -d "$cache/tesseract-5.5.0" || tar -xzf "$cache/tesseract.tar.gz" -C "$cache"
test -d "$cache/leptonica-1.85.0" || tar -xzf "$cache/leptonica.tar.gz" -C "$cache"
for abi in ${ZIRAN_ANDROID_ABIS:-armeabi-v7a arm64-v8a}; do
  case "$abi" in
    armeabi-v7a) cc=armv7a-linux-androideabi21-clang ;;
    arm64-v8a) cc=aarch64-linux-android21-clang ;;
    x86) cc=i686-linux-android21-clang ;;
    x86_64) cc=x86_64-linux-android21-clang ;;
    *) echo "Unsupported ABI: $abi" >&2; exit 1 ;;
  esac
  prefix=$deps/$abi
  mkdir -p "$prefix/lib/pkgconfig" "$cache/$abi"
  export PKG_CONFIG_PATH= PKG_CONFIG_SYSROOT_DIR=
  export PKG_CONFIG_LIBDIR=$prefix/lib/pkgconfig
  # Bridge Tesseract's CMake target to the CPU detection shipped in the NDK.
  # This is local CPU probing, not a Google service or downloaded SDK.
  mkdir -p "$prefix/lib/cmake/CpuFeaturesNdkCompat" "$prefix/include/ndk_compat"
  "$tools/$cc" -O2 -fPIC -c "$ndk/sources/android/cpufeatures/cpu-features.c" -o "$cache/$abi/cpufeatures.o"
  "$tools/llvm-ar" rcs "$prefix/lib/libcpufeatures.a" "$cache/$abi/cpufeatures.o"
  cp "$ndk/sources/android/cpufeatures/cpu-features.h" "$prefix/include/ndk_compat/"
  cat > "$prefix/lib/cmake/CpuFeaturesNdkCompat/CpuFeaturesNdkCompatConfig.cmake" <<EOF
add_library(CpuFeatures::ndk_compat STATIC IMPORTED)
set_target_properties(CpuFeatures::ndk_compat PROPERTIES IMPORTED_LOCATION "$prefix/lib/libcpufeatures.a" INTERFACE_INCLUDE_DIRECTORIES "$prefix/include/ndk_compat")
EOF
  cmake -S "$cache/leptonica-1.85.0" -B "$cache/$abi/leptonica" \
    -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI="$abi" -DANDROID_PLATFORM=android-21 \
    -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_LIBDIR=lib \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
    -DBUILD_SHARED_LIBS=OFF -DBUILD_PROG=OFF -DSW_BUILD=OFF \
    -DENABLE_ZLIB=OFF -DENABLE_PNG=OFF -DENABLE_GIF=OFF -DENABLE_JPEG=OFF \
    -DENABLE_TIFF=OFF -DENABLE_WEBP=OFF -DENABLE_OPENJPEG=OFF
  cmake --build "$cache/$abi/leptonica" -j2
  cmake --install "$cache/$abi/leptonica"
  # Leptonica's CMake generator names its pkg-config file by configuration.
  cp "$prefix/lib/pkgconfig/lept_Release.pc" "$prefix/lib/pkgconfig/lept.pc"
  cmake -S "$cache/tesseract-5.5.0" -B "$cache/$abi/tesseract" \
    -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI="$abi" -DANDROID_PLATFORM=android-21 -DANDROID_STL=c++_static \
    -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_PREFIX_PATH="$prefix" \
    -DLeptonica_DIR="$prefix/lib/cmake/leptonica" \
    -DCpuFeaturesNdkCompat_DIR="$prefix/lib/cmake/CpuFeaturesNdkCompat" \
    -DCMAKE_INSTALL_LIBDIR=lib -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DBUILD_SHARED_LIBS=OFF \
    -DBUILD_TRAINING_TOOLS=OFF -DBUILD_TESTS=OFF -DSW_BUILD=OFF \
    -DOPENMP_BUILD=OFF -DGRAPHICS_DISABLED=ON -DDISABLED_LEGACY_ENGINE=ON \
    -DDISABLE_ARCHIVE=ON -DDISABLE_CURL=ON -DDISABLE_TIFF=ON -DENABLE_NATIVE=OFF \
    -DLEPT_TIFF_RESULT=1
  cmake --build "$cache/$abi/tesseract" -j2
  cmake --install "$cache/$abi/tesseract"
  cat > "$cache/$abi/model.S" <<EOF
.section .rodata
.global zx_ocr_model_start
.global zx_ocr_model_end
.balign 16
zx_ocr_model_start:
.incbin "$cache/eng.traineddata"
zx_ocr_model_end:
.section .note.GNU-stack,"",%progbits
EOF
  "$tools/$cc" -c "$cache/$abi/model.S" -o "$cache/$abi/model.o"
  "$tools/llvm-ar" rcs "$prefix/lib/libziran-ocr-model.a" "$cache/$abi/model.o"
  cat > "$prefix/lib/pkgconfig/ziran-ocr-model.pc" <<EOF
prefix=$prefix
libdir=\${prefix}/lib
Name: ziran-ocr-model
Description: Embedded pinned English Tesseract LSTM model
Version: 4.1.0
Libs: -L\${libdir} -lziran-ocr-model -lcpufeatures -lc++_static -lc++abi -lm
EOF
  mkdir -p "$prefix/share/licenses/ziran-ocr"
  cp "$cache/tesseract-5.5.0/LICENSE" "$prefix/share/licenses/ziran-ocr/Tesseract-LICENSE"
  cp "$cache/leptonica-1.85.0/leptonica-license.txt" "$prefix/share/licenses/ziran-ocr/Leptonica-LICENSE"
  cp "$ndk/sources/android/cpufeatures/NOTICE" "$prefix/share/licenses/ziran-ocr/NDK-cpufeatures-NOTICE"
  rm -rf -- "$cache/$abi"
done
