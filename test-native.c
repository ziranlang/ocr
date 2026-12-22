#define _POSIX_C_SOURCE 200809L
#include "services.h"
#include "core.h"
#include "../json/host.h"
#include <assert.h>
#include <cairo.h>
#include <locale.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
void zx_ocr_core_prepare(ZxRuntime *, void *);
static unsigned char *pixels;
static size_t pixels_length;

static int load(void *host, int id, const unsigned char **data, size_t *length,
                const char **mime, int *edge) {
  (void)host;
  (void)id;
  *data = pixels;
  *length = pixels_length;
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

/* Replies are raw JSON data. A value with no RFC 8259 form is a defect in
 * this provider: fail with its name instead of dropping it. */
static ZxValue ocr_wire(ZxRuntime *r, ZxValue data) {
  ZiranJsonHostResult written = ziran_json_host_write(r, data);
  if (written.error) {
    zx_error("ocr JSON data: %s", written.error);
  }
  return written.value;
}

static ZxValue send(ZxRuntime *r, const char *name, ZxValue body) {
  ZxValue result = r->call_service(r, zx_utf8(r, name), ocr_wire(r, body));
  return ziran_json_host_read(r, result).value;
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

static int pgm_number(FILE *file) {
  int c;
  do {
    c = fgetc(file);
    if (c == '#') {
      while (c != '\n' && c != EOF) {
        c = fgetc(file);
      }
    }
  } while (c == ' ' || c == '\n' || c == '\r' || c == '\t');
  int value = 0;
  assert(c >= '0' && c <= '9');
  do {
    value = value * 10 + c - '0';
    c = fgetc(file);
  } while (c >= '0' && c <= '9');
  assert(c == ' ' || c == '\n' || c == '\r' || c == '\t');
  return value;
}

int main(int argc, char **argv) {
  assert(argc == 1 || argc == 2 || argc == 4);
  /* GTK apps run providers in the user's locale, here one with a decimal comma. */
  assert(setlocale(LC_NUMERIC, ""));
  const char *sign = localeconv()->decimal_point;
  int spread = argc == 2 && !strcmp(argv[1], "--english-spread");
  assert(argc != 2 || spread);
  ZxRuntime r = {0};
  int width = spread ? 1800 : 1000, height = 1400;
  const char *expected[] = {argc == 4 ? argv[2]
                            : spread  ? "2026-12-18"
                                      : "2026-12-16",
                            argc == 4 ? argv[3]
                            : spread  ? "2026-12-19"
                                      : "2026-12-17",
                            "2026-12-20", "2026-12-21"};
  size_t expected_count = spread ? 4 : 2;
  if (argc == 4) {
    FILE *file = fopen(argv[1], "rb");
    assert(file && fgetc(file) == 'P' && fgetc(file) == '5');
    width = pgm_number(file);
    height = pgm_number(file);
    assert(width > 0 && width <= 4096 && height > 0 && height <= 4096 &&
           pgm_number(file) == 255);
    pixels_length = 8 + (size_t)width * height;
    pixels = malloc(pixels_length);
    assert(pixels &&
           fread(pixels + 8, 1, pixels_length - 8, file) == pixels_length - 8);
    fclose(file);
  } else {
    pixels_length = 8 + (size_t)width * height;
    pixels = malloc(pixels_length);
    assert(pixels);
    cairo_surface_t *surface =
        cairo_image_surface_create(CAIRO_FORMAT_RGB24, width, height);
    cairo_t *draw = cairo_create(surface);
    cairo_set_source_rgb(draw, 1, 1, 1);
    cairo_paint(draw);
    cairo_set_source_rgb(draw, 0, 0, 0);
    cairo_select_font_face(draw, "DejaVu Sans", CAIRO_FONT_SLANT_NORMAL,
                           CAIRO_FONT_WEIGHT_NORMAL);
    if (spread) {
      const char *headings[] = {"Friday, 18 December 2026",
                                "Saturday, 19 December 2026",
                                "Sunday, 20 December 2026", "Monday, 21 December 2026"};
      cairo_set_font_size(draw, 30);
      for (int i = 0; i < 4; i++) {
        cairo_move_to(draw, i % 2 ? 950 : 60, i < 2 ? 100 : 800);
        cairo_show_text(draw, headings[i]);
      }
    } else {
      cairo_set_font_size(draw, 40);
      cairo_move_to(draw, 350, 100);
      cairo_show_text(draw, "2026-12-16");
      cairo_move_to(draw, 120, 220);
      cairo_show_text(draw, "Original garden notes");
      cairo_move_to(draw, 350, 800);
      cairo_show_text(draw, "2026-12-17");
      cairo_move_to(draw, 120, 920);
      cairo_show_text(draw, "Second day notes");
    }
    cairo_surface_flush(surface);
    int stride = cairo_image_surface_get_stride(surface);
    unsigned char *data = cairo_image_surface_get_data(surface);
    for (int y = 0; y < height; y++) {
      for (int x = 0; x < width; x++) {
        pixels[8 + y * width + x] = data[y * stride + x * 4];
      }
    }
    cairo_destroy(draw);
    cairo_surface_destroy(surface);
  }
  int image = zx_image_provider(&r, load, loaded, NULL) + 1;
  zx_ocr_core_prepare(&r, NULL);
  unsigned char *original = malloc((size_t)width * height);
  assert(original);
  memcpy(original, pixels + 8, (size_t)width * height);
  const int turns[] = {0, 90, 270};
  for (size_t test = 0; test < 3; test++) {
    int turn = turns[test];
    assert(ocr_rotate(original, width, height, (360 - turn) % 360, pixels + 8));
    int rw = turn ? height : width, rh = turn ? width : height;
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
    ZxValue words = field(&r, reply, "words");
    int fractions = 0;
    for (size_t i = 0; i < words.heap->length; i++) {
      double conf = field(&r, words.heap->items[i], "conf").number;
      fractions += conf != floor(conf);
    }
    assert(fractions);
    ZxValue k[] = {zx_utf8(&r, "image"), zx_utf8(&r, "words")},
            v[] = {zx_number(image), field(&r, reply, "words")};
    ZxValue extraction = zx_object(&r, k, v, 2);
    zx_set(&r, extraction, zx_utf8(&r, "rotation"), zx_number(turn));
    zx_set(&r, extraction, zx_utf8(&r, "op"), zx_utf8(&r, "extract"));
    reply = send(&r, "ocr", extraction);
    assert(equal(&r, field(&r, reply, "state"), "done"));
    ZxValue blocks = field(&r, reply, "blocks");
    assert(blocks.type == ZX_ARRAY && blocks.heap->length == expected_count);
    for (size_t i = 0; i < expected_count; i++) {
      assert(equal(&r, field(&r, blocks.heap->items[i], "date"), expected[i]));
    }
    if (argc == 1) {
      assert(field(&r, blocks.heap->items[0], "ink").heap->length == 1);
    }
    printf("OCR registered %s / %s at %d degrees\n", expected[0], expected[1], turn);
  }
  free(original);
  free(pixels);
  zx_dispose(&r);
  printf("Native real OCR + date registration + original geometry at 0/90/270 degrees "
         "passed with decimal sign %s\n",
         sign);
  return 0;
}
