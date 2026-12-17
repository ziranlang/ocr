# Android OCR engine

From the SDK root run `sh modules/ocr/android/build.sh`. Select ABIs with
`ZIRAN_ANDROID_ABIS` (default `armeabi-v7a arm64-v8a`) and dependency destination
with `ZIRAN_ANDROID_DEPS`, matching `android/packages.sh`.

The build downloads and SHA-256 checks Tesseract 5.5.0 (Apache-2.0), Leptonica
1.85.0 (BSD-2-Clause), and tessdata_fast 4.1.0 English (Apache-2.0). It builds
static PIC libraries and embeds the 4.1 MB English traineddata into a separate
archive. Source and intermediates stay in the user cache. The Android NDK's
CPU feature detector supplies local SIMD detection. No Play Services, cloud
API, runtime download, system OCR executable, or alternate engine is used.

The provider uses Tesseract's C API, LSTM-only mode, single-block segmentation
(PSM 6), and a 30-second recognition deadline. One job runs per runtime.
Cancellation asks the engine to stop and joins its worker before releasing
pixels. Tesseract initialization is not interruptible. Input is the image
provider's `image/x-ziran-gray` little-endian width/height plus luma plane,
bounded to 4096 by 4096. Rotation precedes recognition; word rectangles refer
to the rotated plane, matching Linux. Poll results contain text and word-level
confidence in Tesseract's 0–100 scale. English printed text is the only bundled
language; this model does not promise reliable handwriting recognition.

Build outputs expose pkg-config packages `tesseract` and `ziran-ocr-model`.
Missing dependencies are build errors. License notices are installed under
the dependency prefix's `share/licenses/ziran-ocr`; APK distributors must carry
the Tesseract/model Apache-2.0 and Leptonica/NDK notices with their notices.
