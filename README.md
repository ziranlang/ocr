# OCR and original ink

`ziran/ocr/ocr` recognizes an upright camera grayscale image using a real host
engine. `recognize(imageId, rotation)` starts a job; `poll()` reports `working`,
`done`, or `error`, with recognized text and word bounds. `cancel()` discards it.
Linux runs the installed Tesseract executable with TSV output. Missing engines
or language data return an error. Android uses the Tesseract C API; see
[the Android build instructions](android/README.md).

`extract(imageId, words)` registers writing regions using valid ISO date
headings or full English dates such as `Wednesday, 23 December 2026`.
English headings may omit the weekday; if present it must match the date.
Only nearby consecutive words on the same baseline form a heading. Full month
names, strict calendar validation and actual bounds of every heading word
prevent joining separate lines or guessing unread text. Returned dates use ISO.
Side-by-side headings divide a spread;
subsequent headings end the preceding region. It returns dated text blocks and
original ink as numeric `M`/`L` paths. No image is embedded in those paths and no
font is used to reconstruct handwriting. The caller must keep the image
provider slot alive until extraction completes. No date produces `error/date`.

`core.h` is a standalone C99 API, independent of the runtime and host engine.
The original implementation uses Otsu thresholding, long thin horizontal ruling
suppression, small square checkbox border suppression, Zhang–Suen thinning,
graph tracing and exact collinear
simplification. It preserves crossing pen strokes during ruling suppression.
It does not perform perspective correction, infer unread dates, or remove
arbitrary printed artwork or prefilled task text. Date registration excludes
the header/moon band above the date; column labels below it remain. Thin
horizontal pen strokes spanning over 40% of the region and small drawn squares
are inherently ambiguous with ruling/checkboxes. Review remains necessary.

Limits: image edges 4096 pixels, region area 4,194,304 pixels, 10,000 OCR words,
64 dated blocks, 5,000 paths, 2,000,000 path characters per page, 256 thinning
iterations, and 30 seconds per recognition job. Exceeding a budget returns an
error; partial geometry is discarded. Geometry contains bounded nonnegative
coordinates local to each region. The portable API accepts borrowed grayscale
bytes and sends borrowed path strings to a callback.

Reuse decision: the existing `camera` image-provider contract supplies pixels;
the existing Linux OCR protocol supplies real Tesseract TSV. No existing SDK
contour/skeleton/date-region core was present. Thresholding, thinning and graph
tracing were implemented once here in C99 under BSD-3-Clause. Tesseract 5.5.0
(Apache-2.0), Leptonica 1.85.0 (BSD-2-Clause), and tessdata_fast 4.1.0
(Apache-2.0) remain external Android engine dependencies with pinned digests.
Their source/build inputs are documented in `android/build.sh`.

Checks from the SDK root:

```sh
cc -std=c99 -Wall -Wextra -Werror -pedantic -fsanitize=address,undefined modules/ocr/core.c modules/ocr/test-core.c -lm -o /tmp/ocr-core-check
/tmp/ocr-core-check
python3 modules/ocr/test-native.py
# Optional actual two-date PDF audit (PDF is read only):
python3 modules/ocr/test-native.py --pdf /path/to/reading.pdf --start 2026-12-18 --pages 7
```

The native fixture exercises actual Tesseract recognition, word bounds,
date registration and original pixel geometry. It requires Cairo, Tesseract
and its installed English language model. Android build/device checks are
separate; a successful Linux test does not establish Android behavior.
