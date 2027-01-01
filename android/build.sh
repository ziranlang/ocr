#!/bin/sh
set -eu
# Tesseract 5.5.0 (Apache-2.0), Leptonica 1.85.0 (BSD-2-Clause),
# tessdata_fast 4.1.0 English LSTM model (Apache-2.0). No network at runtime.
root=$(CDPATH= cd -- "$(dirname "$0")/../../.." && pwd)
. "$root/tools/kept.sh"
cache=$tools/android/ocr
deps=${ZIRAN_ANDROID_DEPS:-$root/build/android-deps}
case "$deps" in /*) ;; *) deps=$root/$deps ;; esac
sdk=${ANDROID_SDK_ROOT:-${ANDROID_HOME:-$HOME/Android/Sdk}}
ndk=${ANDROID_NDK_HOME:-$(ls -d "$sdk"/ndk/* | sort -V | tail -1)}
ndk=$(realpath "$ndk")
keep_in "$cache"
bin=$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin
fetch https://codeload.github.com/tesseract-ocr/tesseract/tar.gz/refs/tags/5.5.0 "$cache/tesseract.tar.gz" f2fb34ca035b6d087a42875a35a7a5c4155fa9979c6132365b1e5a28ebc3fc11
fetch https://codeload.github.com/DanBloomberg/leptonica/tar.gz/refs/tags/1.85.0 "$cache/leptonica.tar.gz" c01376bce0379d4ea4bc2ec5d5cbddaa49e2f06f88242619ab8c059e21adf233
fetch https://raw.githubusercontent.com/tesseract-ocr/tessdata_fast/4.1.0/eng.traineddata "$cache/eng.traineddata" 7d4322bd2a7749724879683fc3912cb542f19906c83bcc1a52132556427170b2
start_work
tar -xzf "$cache/tesseract.tar.gz" -C "$work"
tar -xzf "$cache/leptonica.tar.gz" -C "$work"
for abi in ${ZIRAN_ANDROID_ABIS:-armeabi-v7a arm64-v8a}; do
  case "$abi" in
    armeabi-v7a) cc=armv7a-linux-androideabi21-clang ;;
    arm64-v8a) cc=aarch64-linux-android21-clang ;;
    x86) cc=i686-linux-android21-clang ;;
    x86_64) cc=x86_64-linux-android21-clang ;;
    *) echo "Unsupported ABI: $abi" >&2; exit 1 ;;
  esac
  prefix=$deps/$abi
  mkdir -p "$prefix/lib/pkgconfig" "$work/$abi"
  export PKG_CONFIG_PATH= PKG_CONFIG_SYSROOT_DIR=
  export PKG_CONFIG_LIBDIR=$prefix/lib/pkgconfig
  # Bridge Tesseract's CMake target to the CPU detection shipped in the NDK.
  # This is local CPU probing, not a Google service or downloaded SDK.
  mkdir -p "$prefix/lib/cmake/CpuFeaturesNdkCompat" "$prefix/include/ndk_compat"
  "$bin/$cc" -O2 -fPIC -c "$ndk/sources/android/cpufeatures/cpu-features.c" -o "$work/$abi/cpufeatures.o"
  "$bin/llvm-ar" rcs "$prefix/lib/libcpufeatures.a" "$work/$abi/cpufeatures.o"
  cp "$ndk/sources/android/cpufeatures/cpu-features.h" "$prefix/include/ndk_compat/"
  cat > "$prefix/lib/cmake/CpuFeaturesNdkCompat/CpuFeaturesNdkCompatConfig.cmake" <<EOF
add_library(CpuFeatures::ndk_compat STATIC IMPORTED)
set_target_properties(CpuFeatures::ndk_compat PROPERTIES IMPORTED_LOCATION "$prefix/lib/libcpufeatures.a" INTERFACE_INCLUDE_DIRECTORIES "$prefix/include/ndk_compat")
EOF
  cmake -S "$work/leptonica-1.85.0" -B "$work/$abi/leptonica" \
    -DCMAKE_TOOLCHAIN_FILE="$ndk/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI="$abi" -DANDROID_PLATFORM=android-21 \
    -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_LIBDIR=lib \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
    -DBUILD_SHARED_LIBS=OFF -DBUILD_PROG=OFF -DSW_BUILD=OFF \
    -DENABLE_ZLIB=OFF -DENABLE_PNG=OFF -DENABLE_GIF=OFF -DENABLE_JPEG=OFF \
    -DENABLE_TIFF=OFF -DENABLE_WEBP=OFF -DENABLE_OPENJPEG=OFF
  cmake --build "$work/$abi/leptonica" -j2
  cmake --install "$work/$abi/leptonica"
  # Leptonica's CMake generator names its pkg-config file by configuration.
  cp "$prefix/lib/pkgconfig/lept_Release.pc" "$prefix/lib/pkgconfig/lept.pc"
  cmake -S "$work/tesseract-5.5.0" -B "$work/$abi/tesseract" \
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
  cmake --build "$work/$abi/tesseract" -j2
  cmake --install "$work/$abi/tesseract"
  cat > "$work/$abi/model.S" <<EOF
.section .rodata
.global zx_ocr_model_start
.global zx_ocr_model_end
.balign 16
zx_ocr_model_start:
.incbin "$cache/eng.traineddata"
zx_ocr_model_end:
.section .note.GNU-stack,"",%progbits
EOF
  "$bin/$cc" -c "$work/$abi/model.S" -o "$work/$abi/model.o"
  "$bin/llvm-ar" rcs "$prefix/lib/libziran-ocr-model.a" "$work/$abi/model.o"
  cat > "$prefix/lib/pkgconfig/ziran-ocr-model.pc" <<EOF
prefix=$prefix
libdir=\${prefix}/lib
Name: ziran-ocr-model
Description: Embedded pinned English Tesseract LSTM model
Version: 4.1.0
Libs: -L\${libdir} -lziran-ocr-model -lcpufeatures -lc++_static -lc++abi -lm
EOF
  mkdir -p "$prefix/share/licenses/ziran-ocr"
  cp "$work/tesseract-5.5.0/LICENSE" "$prefix/share/licenses/ziran-ocr/Tesseract-LICENSE"
  cp "$work/leptonica-1.85.0/leptonica-license.txt" "$prefix/share/licenses/ziran-ocr/Leptonica-LICENSE"
  cp "$ndk/sources/android/cpufeatures/NOTICE" "$prefix/share/licenses/ziran-ocr/NDK-cpufeatures-NOTICE"
done
