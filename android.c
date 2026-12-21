#include "services.h"
#include "geometry.h"
#include "zx/heap.h"
#include "../json/host.h"
#include <tesseract/capi.h>
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

extern const unsigned char zx_ocr_model_start[], zx_ocr_model_end[];

typedef struct {
  pthread_t thread;
  pthread_mutex_t mutex;
  int running, cancelled, job, state, width, height;
  unsigned char *pixels;
  char *output;
  const char *reason;
} Ocr;

static ZxValue field(ZxRuntime *r, ZxValue object, const char *key) {
  return object.type == ZX_OBJECT ? zx_get(r, object, zx_utf8(r, key)) : zx_void();
}

static int eq(ZxRuntime *r, ZxValue value, const char *expected) {
  if (value.type != ZX_STRING) {
    return 0;
  }
  ZxValue text = zx_utf8(r, expected);
  return value.heap->length == text.heap->length &&
         !memcmp(value.heap->text, text.heap->text,
                 value.heap->length * sizeof(uint16_t));
}

static void clear(Ocr *o) {
  pthread_mutex_lock(&o->mutex);
  o->cancelled = 1;
  pthread_mutex_unlock(&o->mutex);
  if (o->running) {
    pthread_join(o->thread, NULL);
  }
  o->running = 0;
  free(o->pixels);
  o->pixels = NULL;
  free(o->output);
  o->output = NULL;
  o->state = 0;
  o->reason = NULL;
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

static ZxValue status(ZxRuntime *r, Ocr *o) {
  ZxValue k[] = {zx_utf8(r, "state"), zx_utf8(r, "job"), zx_utf8(r, "reason")};
  ZxValue v[] = {zx_utf8(r, o->state == 1   ? "working"
                            : o->state == 2 ? "done"
                            : o->state == 3 ? "error"
                                            : "idle"),
                 zx_number(o->job), zx_utf8(r, o->reason ? o->reason : "")};
  ZxValue result = zx_object(r, k, v, 3);
  if (o->state == 2) {
    ZxValue words = zx_array(r, NULL, 0);
    size_t length = strlen(o->output);
    char *copy = strdup(o->output), *text = calloc(length + 1, 1);
    if (!copy || !text) {
      free(copy);
      free(text);
      o->state = 3;
      o->reason = "memory";
      return status(r, o);
    }
    char *save = NULL, *row = strtok_r(copy, "\n", &save);
    size_t count = 0, at = 0;
    int lastblock = -1, lastpar = -1, lastline = -1;
    /* The C API returns TSV rows without the CLI header. */
    for (; row && count < 10000; row = strtok_r(NULL, "\n", &save)) {
      char *cols[12];
      size_t n = 1;
      cols[0] = row;
      for (char *p = row; *p && n < 12; p++) {
        if (*p == '\t') {
          *p = 0;
          cols[n++] = p + 1;
        }
      }
      if (n != 12 || strcmp(cols[0], "5") || !cols[11][0]) {
        continue;
      }
      int block = atoi(cols[2]), par = atoi(cols[3]), line = atoi(cols[4]);
      int x = atoi(cols[6]), y = atoi(cols[7]), w = atoi(cols[8]), h = atoi(cols[9]);
      double conf = strtod(cols[10], NULL);
      if (x < 0 || y < 0 || w <= 0 || h <= 0 || !isfinite(conf) || conf < 0 ||
          conf > 100) {
        continue;
      }
      if (at) {
        text[at++] =
            block != lastblock || par != lastpar || line != lastline ? '\n' : ' ';
      }
      size_t len = strlen(cols[11]);
      memcpy(text + at, cols[11], len);
      at += len;
      text[at] = 0;
      lastblock = block;
      lastpar = par;
      lastline = line;
      ZxValue keys[] = {zx_utf8(r, "text"), zx_utf8(r, "x"), zx_utf8(r, "y"),
                        zx_utf8(r, "w"),    zx_utf8(r, "h"), zx_utf8(r, "conf")};
      ZxValue values[] = {zx_utf8(r, cols[11]), zx_number(x), zx_number(y),
                          zx_number(w),         zx_number(h), zx_number(conf)};
      zx_set(r, words, zx_number(count++), zx_object(r, keys, values, 6));
    }
    zx_set(r, result, zx_utf8(r, "text"), zx_utf8(r, text));
    zx_set(r, result, zx_utf8(r, "words"), words);
    free(copy);
    free(text);
  }
  return ocr_wire(r, result);
}

static bool cancelled(void *opaque, int words) {
  (void)words;
  Ocr *o = opaque;
  pthread_mutex_lock(&o->mutex);
  int stop = o->cancelled;
  pthread_mutex_unlock(&o->mutex);
  return stop != 0;
}

static void *run(void *opaque) {
  Ocr *o = opaque;
  TessBaseAPI *api = TessBaseAPICreate();
  ETEXT_DESC *monitor = TessMonitorCreate();
  char *output = NULL;
  if (api && monitor &&
      !TessBaseAPIInit5(api, (const char *)zx_ocr_model_start,
                        (int)(zx_ocr_model_end - zx_ocr_model_start), "eng",
                        OEM_LSTM_ONLY, NULL, 0, NULL, NULL, 0, 0)) {
    TessMonitorSetCancelFunc(monitor, cancelled);
    TessMonitorSetCancelThis(monitor, o);
    TessMonitorSetDeadlineMSecs(monitor, 30000);
    TessBaseAPISetPageSegMode(api, PSM_SINGLE_BLOCK);
    TessBaseAPISetImage(api, o->pixels, o->width, o->height, 1, o->width);
    TessBaseAPISetSourceResolution(api, 300);
    if (!cancelled(o, 0) && !TessBaseAPIRecognize(api, monitor)) {
      output = TessBaseAPIGetTsvText(api, 0);
    }
  }
  pthread_mutex_lock(&o->mutex);
  if (output && strlen(output) < 4u * 1024u * 1024u) {
    o->output = strdup(output);
  }
  o->state = o->output ? 2 : 3;
  o->reason = o->output ? NULL : "engine";
  pthread_mutex_unlock(&o->mutex);
  if (output) {
    TessDeleteText(output);
  }
  if (monitor) {
    TessMonitorDelete(monitor);
  }
  if (api) {
    TessBaseAPIDelete(api);
  }
  return NULL;
}

static uint32_t u32(const unsigned char *p) {
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
         (uint32_t)p[3] << 24;
}

static const char *recognize(ZxRuntime *r, Ocr *o, ZxValue input) {
  ZxValue image = field(r, input, "image"), rotation = field(r, input, "rotation");
  if (image.type != ZX_NUMBER || !isfinite(image.number) || image.number < 1 ||
      image.number > 2147483647 || floor(image.number) != image.number) {
    return "image";
  }
  double angle = rotation.type == ZX_VOID     ? 0
                 : rotation.type == ZX_NUMBER ? rotation.number
                                              : -1;
  if (angle != 0 && angle != 90 && angle != 180 && angle != 270) {
    return "request";
  }
  int turn = (int)angle;
  const ZxImageProvider *provider = zx_image_provider_for(r, (int)image.number);
  const unsigned char *bytes = NULL;
  size_t length = 0;
  const char *mime = NULL;
  int edge = 0;
  if (!provider ||
      !provider->load(provider->host, (int)image.number, &bytes, &length, &mime,
                      &edge) ||
      !bytes) {
    return "image";
  }
  if (!mime || strcmp(mime, "image/x-ziran-gray") || length < 8) {
    return "format";
  }
  uint32_t w = u32(bytes), h = u32(bytes + 4);
  if (!w || !h || w > 4096 || h > 4096 || length != 8 + (size_t)w * h) {
    return "format";
  }
  clear(o);
  o->width = turn == 90 || turn == 270 ? h : w;
  o->height = turn == 90 || turn == 270 ? w : h;
  o->pixels = malloc((size_t)w * h);
  if (!o->pixels) {
    return "memory";
  }
  for (int y = 0; y < o->height; y++) {
    for (int x = 0; x < o->width; x++) {
      uint32_t sx = x, sy = y;
      if (turn == 90) {
        sx = y;
        sy = h - 1 - x;
      } else if (turn == 180) {
        sx = w - 1 - x;
        sy = h - 1 - y;
      } else if (turn == 270) {
        sx = w - 1 - y;
        sy = x;
      }
      o->pixels[(size_t)y * o->width + x] = bytes[8 + (size_t)sy * w + sx];
    }
  }
  o->cancelled = 0;
  o->state = 1;
  o->job = o->job == 2147483647 ? 1 : o->job + 1;
  if (pthread_create(&o->thread, NULL, run, o)) {
    o->state = 3;
    return "thread";
  }
  o->running = 1;
  return NULL;
}

static ZxValue call(ZxRuntime *r, void *host, ZxValue request) {
  Ocr *o = host;
  if (request.type != ZX_STRING || request.heap->length > 2097152) {
    Ocr error = {.state = 3, .reason = "request"};
    return status(r, &error);
  }
  ZxValue input = ziran_json_host_read(r, request).value, op = field(r, input, "op");
  if (eq(r, op, "extract")) {
    return zx_ocr_geometry(r, request);
  }
  if (request.heap->length > 512) {
    Ocr error = {.state = 3, .reason = "request"};
    return status(r, &error);
  }
  if (eq(r, op, "cancel")) {
    clear(o);
    return status(r, o);
  }
  pthread_mutex_lock(&o->mutex);
  if (eq(r, op, "poll")) {
    ZxValue reply = status(r, o);
    pthread_mutex_unlock(&o->mutex);
    return reply;
  }
  int busy = o->state == 1;
  pthread_mutex_unlock(&o->mutex);
  if (eq(r, op, "recognize")) {
    if (busy) {
      Ocr error = {.state = 3, .reason = "busy"};
      return status(r, &error);
    }
    const char *reason = recognize(r, o, input);
    pthread_mutex_lock(&o->mutex);
    if (reason) {
      o->state = 3;
      o->reason = reason;
    }
    ZxValue reply = status(r, o);
    pthread_mutex_unlock(&o->mutex);
    return reply;
  }
  Ocr error = {.state = 3, .reason = "request"};
  return status(r, &error);
}

static void dispose(void *host) {
  Ocr *o = host;
  clear(o);
  pthread_mutex_destroy(&o->mutex);
  free(o);
}

void zx_ocr_prepare(ZxRuntime *r, void *platform) {
  (void)platform;
  Ocr *o = calloc(1, sizeof *o);
  if (!o || pthread_mutex_init(&o->mutex, NULL)) {
    zx_error("cannot allocate OCR service");
  }
  zx_register_service(r, "ocr", call, o, dispose);
}
