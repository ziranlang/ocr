#include "core.h"
#include "geometry.h"
#include "services.h"
#include "../json/host.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

static ZxValue field(ZxRuntime *r, ZxValue v, const char *k) {
  return v.type == ZX_OBJECT ? zx_get(r, v, zx_utf8(r, k)) : zx_void();
}

/* Replies are raw JSON data. A value with no RFC 8259 form is a defect in
 * this provider: fail with its name instead of dropping it. */
static ZxValue ocr_wire(ZxRuntime *r, ZxValue data) {
  ZiranJsonHostResult written = ziran_json_host_write(r, data);
  if (written.error) {
    zx_error("ocr JSON data: %s", written.error);
  }
  return written.value;
}

static ZxValue failure(ZxRuntime *r, const char *s) {
  ZxValue k[] = {zx_utf8(r, "state"), zx_utf8(r, "reason")},
          v[] = {zx_utf8(r, "error"), zx_utf8(r, s)};
  return ocr_wire(r, zx_object(r, k, v, 2));
}

static int integer(ZxValue v, int min, int max) {
  return v.type == ZX_NUMBER && isfinite(v.number) && v.number >= min &&
         v.number <= max && floor(v.number) == v.number;
}

typedef struct {
  ZxRuntime *runtime;
  ZxValue paths;
  size_t count, characters;
} Sink;

static int path(void *host, const char *s) {
  Sink *sink = host;
  sink->characters += strlen(s);
  if (sink->characters > OCR_MAX_GEOMETRY || sink->count >= OCR_MAX_PATHS) {
    return 0;
  }
  zx_set(sink->runtime, sink->paths, zx_number(sink->count++),
         zx_utf8(sink->runtime, s));
  return 1;
}

static uint32_t u32(const unsigned char *p) {
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
         (uint32_t)p[3] << 24;
}

ZxValue zx_ocr_geometry(ZxRuntime *r, ZxValue request) {
  if (request.type != ZX_STRING || request.heap->length > 2097152) {
    return failure(r, "request");
  }
  ZxValue input = ziran_json_host_read(r, request).value;
  ZxValue id = field(r, input, "image"), list = field(r, input, "words");
  if (!integer(id, 1, 2147483647) || list.type != ZX_ARRAY ||
      list.heap->length > OCR_MAX_WORDS) {
    return failure(r, "request");
  }
  const ZxImageProvider *provider = zx_image_provider_for(r, (int)id.number);
  const unsigned char *bytes = NULL;
  size_t length = 0;
  const char *mime = NULL;
  int edge = 0;
  if (!provider ||
      !provider->load(provider->host, (int)id.number, &bytes, &length, &mime, &edge) ||
      !bytes) {
    return failure(r, "image");
  }
  if (!mime || strcmp(mime, "image/x-ziran-gray") || length < 8) {
    return failure(r, "format");
  }
  int w = (int)u32(bytes), h = (int)u32(bytes + 4);
  if (w < 1 || h < 1 || w > 4096 || h > 4096 || length != 8 + (size_t)w * h) {
    return failure(r, "format");
  }
  ZxValue rotation = field(r, input, "rotation");
  int turn = 0;
  if (rotation.type != ZX_VOID) {
    if (!integer(rotation, 0, 270) ||
        (rotation.number != 0 && rotation.number != 90 && rotation.number != 180 &&
         rotation.number != 270)) {
      return failure(r, "rotation");
    }
    turn = (int)rotation.number;
  }
  unsigned char *upright = NULL;
  const unsigned char *gray = bytes + 8;
  if (turn) {
    upright = malloc((size_t)w * h);
    if (!upright) {
      return failure(r, "memory");
    }
    ocr_rotate(gray, w, h, turn, upright);
    gray = upright;
    if (turn == 90 || turn == 270) {
      int tmp = w;
      w = h;
      h = tmp;
    }
  }
  size_t n = list.heap->length;
  OcrWord *words = calloc(n ? n : 1, sizeof *words);
  OcrBlock regions[OCR_MAX_BLOCKS];
  size_t count = 0;
  const char *error = NULL;
  if (!words) {
    free(upright);
    return failure(r, "memory");
  }
  for (size_t i = 0; i < n; i++) {
    ZxValue v = list.heap->items[i], s = field(r, v, "text"), x = field(r, v, "x"),
            y = field(r, v, "y"), ww = field(r, v, "w"), hh = field(r, v, "h"),
            conf = field(r, v, "conf");
    if (s.type != ZX_STRING || s.heap->length > 4096 || !integer(x, 0, w) ||
        !integer(y, 0, h) || !integer(ww, 1, w) || !integer(hh, 1, h) ||
        conf.type != ZX_NUMBER || !isfinite(conf.number) || conf.number < 0 ||
        conf.number > 100) {
      error = "bounds";
      break;
    }
    words[i] = (OcrWord){zx_to_utf8(r, s), (int)x.number,  (int)y.number,
                         (int)ww.number,   (int)hh.number, conf.number};
    if (!words[i].text) {
      error = "memory";
      break;
    }
  }
  if (!error && !ocr_blocks(words, n, w, h, regions, &count)) {
    error = "bounds";
  }
  if (!error && !count) {
    error = "date";
  }
  ZxValue blocks = zx_array(r, NULL, 0);
  Sink sink = {.runtime = r};
  for (size_t i = 0; i < count && !error; i++) {
    OcrBlock b = regions[i];
    sink.paths = zx_array(r, NULL, 0);
    size_t before = sink.count;
    /* Paths are indexed locally, while budgets apply to the whole page. */
    size_t prior = sink.count;
    sink.count = 0;
    if (!ocr_trace(gray, w, h, b.x, b.y, b.w, b.h, path, &sink)) {
      error = "geometry";
    }
    size_t local = sink.count;
    sink.count += prior;
    if (sink.count > OCR_MAX_PATHS) {
      error = "geometry";
    }
    (void)before;
    if (error) {
      break;
    }
    ZxValue ink = zx_array(r, NULL, 0);
    if (local) {
      ZxValue k[] = {zx_utf8(r, "width"), zx_utf8(r, "height"), zx_utf8(r, "paths")};
      ZxValue v[] = {zx_number(b.w), zx_number(b.h), sink.paths};
      zx_set(r, ink, zx_number(0), zx_object(r, k, v, 3));
    }
    char *text = calloc(1048577, 1);
    size_t used = 0;
    int last_y = -1, last_h = 0;
    if (!text) {
      error = "memory";
      break;
    }
    for (size_t j = 0; j < n; j++) {
      OcrWord *a = &words[j];
      int cx = a->x + a->w / 2, cy = a->y + a->h / 2;
      if (cx < b.x || cx >= b.x + b.w || cy < b.y || cy >= b.y + b.h) {
        continue;
      }
      size_t len = strlen(a->text);
      if (used + len + 2 > 1048576) {
        error = "text";
        break;
      }
      if (used) {
        text[used++] = abs(a->y - last_y) > last_h / 2 ? '\n' : ' ';
      }
      memcpy(text + used, a->text, len);
      used += len;
      last_y = a->y;
      last_h = a->h;
    }
    ZxValue k[] = {zx_utf8(r, "date"), zx_utf8(r, "text"), zx_utf8(r, "ink")},
            v[] = {zx_utf8(r, b.date), zx_utf8(r, text), ink};
    zx_set(r, blocks, zx_number(i), zx_object(r, k, v, 3));
    free(text);
  }
  for (size_t i = 0; i < n; i++) {
    free((void *)words[i].text);
  }
  free(words);
  free(upright);
  if (error) {
    return failure(r, error);
  }
  ZxValue k[] = {zx_utf8(r, "state"), zx_utf8(r, "reason"), zx_utf8(r, "blocks")},
          v[] = {zx_utf8(r, "done"), zx_utf8(r, ""), blocks};
  return ocr_wire(r, zx_object(r, k, v, 3));
}

void zx_ocr_prepare(ZxRuntime *, void *);

void zx_ocr_core_prepare(ZxRuntime *r, void *platform) {
  zx_ocr_prepare(r, platform);
}
