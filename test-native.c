#define _POSIX_C_SOURCE 200809L
#include "services.h"
#include "core.h"
#include "zx/json.h"
#include <assert.h>
#include <cairo.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
void zx_ocr_core_prepare(ZxRuntime *, void *);
static unsigned char pixels[8 + 1000 * 1400];

static int load(void *host, int id, const unsigned char **data, size_t *length,
                const char **mime, int *edge) {
  (void)host;
  (void)id;
  *data = pixels;
  *length = sizeof pixels;
  *mime = "image/x-ziran-gray";
  *edge = 0;
  return 1;
}

static void loaded(void *host, int id, int ok) {
  (void)host;
  (void)id;
  (void)ok;
}

static ZxValue field(ZxRuntime *r, ZxValue v, const char *key) {
  return zx_get(r, v, zx_utf8(r, key));
}

static ZxValue send(ZxRuntime *r, const char *name, ZxValue body) {
  ZxValue result = r->call_service(r, zx_utf8(r, name), zx_json_stringify(r, body));
  return field(r, zx_json_parse(r, result, 1), "value");
}

static ZxValue operation(ZxRuntime *r, const char *op) {
  ZxValue k = zx_utf8(r, "op"), v = zx_utf8(r, op);
  return zx_object(r, &k, &v, 1);
}

static int equal(ZxRuntime *r, ZxValue value, const char *expected) {
  char *s = zx_to_utf8(r, value);
  int ok = s && !strcmp(s, expected);
  free(s);
  return ok;
}

int main(void) {
  ZxRuntime r = {0};
  cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, 1000, 1400);
  cairo_t *draw = cairo_create(surface);
  cairo_set_source_rgb(draw, 1, 1, 1);
  cairo_paint(draw);
  cairo_set_source_rgb(draw, 0, 0, 0);
  cairo_select_font_face(draw, "DejaVu Sans", CAIRO_FONT_SLANT_NORMAL,
                         CAIRO_FONT_WEIGHT_NORMAL);
  cairo_set_font_size(draw, 40);
  cairo_move_to(draw, 350, 100);
  cairo_show_text(draw, "2026-12-16");
  cairo_move_to(draw, 120, 220);
  cairo_show_text(draw, "Original garden notes");
  cairo_move_to(draw, 350, 800);
  cairo_show_text(draw, "2026-12-17");
  cairo_move_to(draw, 120, 920);
  cairo_show_text(draw, "Second day notes");
  cairo_surface_flush(surface);
  int stride = cairo_image_surface_get_stride(surface);
  unsigned char *data = cairo_image_surface_get_data(surface);
  int width = 1000, height = 1400;
  for (int i = 0; i < 4; i++) {
    pixels[i] = (unsigned)width >> (i * 8);
    pixels[i + 4] = (unsigned)height >> (i * 8);
  }
  for (int y = 0; y < 1400; y++) {
    for (int x = 0; x < 1000; x++) {
      pixels[8 + y * 1000 + x] = data[y * stride + x * 4];
    }
  }
  cairo_destroy(draw);
  cairo_surface_destroy(surface);
  int image = zx_image_provider(&r, load, loaded, NULL) + 1;
  zx_ocr_core_prepare(&r, NULL);
  unsigned char *original = malloc(1000 * 1400);
  assert(original);
  memcpy(original, pixels + 8, 1000 * 1400);
  const int turns[] = {0, 90, 270};
  for (size_t test = 0; test < 3; test++) {
    int turn = turns[test];
    assert(ocr_rotate(original, 1000, 1400, (360 - turn) % 360, pixels + 8));
    int rw = turn ? 1400 : 1000, rh = turn ? 1000 : 1400;
    for (int i = 0; i < 4; i++) {
      pixels[i] = (unsigned)rw >> (i * 8);
      pixels[i + 4] = (unsigned)rh >> (i * 8);
    }
    ZxValue request = operation(&r, "recognize");
    zx_set(&r, request, zx_utf8(&r, "image"), zx_number(image));
    zx_set(&r, request, zx_utf8(&r, "rotation"), zx_number(turn));
    ZxValue reply = send(&r, "ocr", request);
    int attempts = 0;
    while (equal(&r, field(&r, reply, "state"), "working") && attempts++ < 600) {
      struct timespec pause = {0, 50000000};
      nanosleep(&pause, NULL);
      reply = send(&r, "ocr", operation(&r, "poll"));
    }
    assert(equal(&r, field(&r, reply, "state"), "done"));
    ZxValue k[] = {zx_utf8(&r, "image"), zx_utf8(&r, "words")},
            v[] = {zx_number(image), field(&r, reply, "words")};
    ZxValue extraction = zx_object(&r, k, v, 2);
    zx_set(&r, extraction, zx_utf8(&r, "rotation"), zx_number(turn));
    zx_set(&r, extraction, zx_utf8(&r, "op"), zx_utf8(&r, "extract"));
    reply = send(&r, "ocr", extraction);
    char *serialized = zx_to_utf8(&r, zx_json_stringify(&r, reply));
    puts(serialized);
    free(serialized);
    assert(equal(&r, field(&r, reply, "state"), "done"));
    ZxValue blocks = field(&r, reply, "blocks");
    assert(blocks.type == ZX_ARRAY && blocks.heap->length == 2);
    assert(equal(&r, field(&r, blocks.heap->items[0], "date"), "2026-12-16"));
    assert(equal(&r, field(&r, blocks.heap->items[1], "date"), "2026-12-17"));
    assert(field(&r, blocks.heap->items[0], "ink").heap->length == 1);
  }
  free(original);
  zx_dispose(&r);
  puts("Native real OCR + date registration + original geometry at 0/90/270 degrees "
       "passed");
  return 0;
}
