# Changes

## Unreleased

- Keep fractions of recognition confidence on systems with a decimal comma.

- Read and write service JSON with the raw `ziran/json` host codec instead of
  the runner's JavaScript `JSON`. Malformed requests fail as before; a reply
  value with no JSON form is now a named error rather than silently omitted.

- Pin ziran/host at 1431970, which builds without the runtime Lua string helper.
- Compare OCR operation text directly as UTF-16 in both native providers,
  removing their dependency on runtime Lua equality.
- Declare the service unavailable in browsers, so web builds of apps that
  include OCR link without it and report recognition as unavailable.
- Register full English printed date headings across real OCR word boxes,
  validate weekdays and calendar dates, and exclude the complete heading bounds.
  Add real rendered-PDF recognition checks alongside the ISO fixture.
- Add bounded C99 ISO date registration and original ink geometry tracing,
  with ruling suppression and collinear simplification.
- Add real Linux Tesseract recognition and the portable OCR service client.
- Add a real Android Tesseract provider with offline embedded English model,
  pinned arm64/ARMv7 engine builds and cancellation/deadline handling.
- Preserve raw-camera rotation in OCR registration and original geometry;
  suppress small checkbox outlines while retaining crossing pen strokes.
