#include "core.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  size_t count;
  char first[4096];
  int reject;
} Result;

static int accept(void *host, const char *s) {
  Result *r = host;
  assert(strlen(s) < 4096);
  assert(s[0] == 'M');
  assert(strspn(s, "MLQZ0123456789., -\n") == strlen(s));
  if (!r->count) {
    strcpy(r->first, s);
  }
  r->count++;
  return !r->reject;
}

int main(void) {
  char date[11];
  assert(ocr_iso_date("Friday 2024-02-29", date) && !strcmp(date, "2024-02-29"));
  assert(!ocr_iso_date("2023-02-29", date));
  assert(!ocr_iso_date("1900-02-29", date));
  assert(ocr_iso_date("2000-02-29", date));
  assert(!ocr_iso_date("12024-02-29", date));
  OcrWord words[] = {{"2026-12-16", 20, 5, 40, 8, 99},
                     {"one", 10, 30, 15, 8, 90},
                     {"2026-12-17", 20, 60, 40, 8, 99}};
  OcrBlock blocks[OCR_MAX_BLOCKS];
  size_t count;
  assert(ocr_blocks(words, 3, 100, 100, blocks, &count) && count == 2);
  assert(blocks[0].y == 13 && blocks[0].h == 47 && blocks[1].y == 68);
  OcrWord spread[] = {{"2026-12-16", 10, 5, 30, 8, 99},
                      {"2026-12-17", 60, 6, 30, 8, 99}};
  assert(ocr_blocks(spread, 2, 100, 100, blocks, &count) && count == 2);
  assert(blocks[0].x + blocks[0].w == blocks[1].x);
  words[0].w = 1000;
  assert(!ocr_blocks(words, 3, 100, 100, blocks, &count));
  unsigned char image[10000];
  memset(image, 255, sizeof image);
  Result r = {0};
  assert(ocr_trace(image, 100, 100, 0, 0, 100, 100, accept, &r) && r.count == 0);
  /* A continuous pen corner simplifies to exactly two segments. */
  for (int y = 10; y <= 40; y++) {
    image[y * 100 + 15] = 0;
  }
  for (int x = 15; x <= 35; x++) {
    image[40 * 100 + x] = 0;
  }
  assert(ocr_trace(image, 100, 100, 0, 0, 100, 100, accept, &r) && r.count == 1);
  assert(!strcmp(r.first, "M15 10L15 40L35 40"));
  memset(image, 255, sizeof image);
  r = (Result){0};
  for (int x = 5; x < 95; x++) {
    image[50 * 100 + x] = 0;
  }
  assert(ocr_trace(image, 100, 100, 0, 0, 100, 100, accept, &r) && r.count == 0);
  for (int y = 20; y <= 80; y++) {
    image[y * 100 + 40] = 0;
  }
  r = (Result){0};
  assert(ocr_trace(image, 100, 100, 0, 0, 100, 100, accept, &r) && r.count == 1);
  assert(!strcmp(r.first, "M40 20L40 80"));
  memset(image, 255, sizeof image);
  for (int k = 10; k <= 24; k++) {
    image[20 * 100 + k] = image[34 * 100 + k] = 0;
  }
  for (int k = 20; k <= 34; k++) {
    image[k * 100 + 10] = image[k * 100 + 24] = 0;
  }
  r = (Result){0};
  assert(ocr_trace(image, 100, 100, 0, 0, 100, 100, accept, &r) && r.count == 0);
  for (int k = 12; k <= 45; k++) {
    image[k * 100 + 17] = 0;
  }
  r = (Result){0};
  assert(ocr_trace(image, 100, 100, 0, 0, 100, 100, accept, &r) && r.count == 1);
  assert(!strcmp(r.first, "M17 12L17 45"));
  r = (Result){.reject = 1};
  assert(!ocr_trace(image, 100, 100, 0, 0, 100, 100, accept, &r));
  assert(!ocr_trace(image, 100, 100, 90, 0, 20, 20, accept, &r));
  puts("OCR core: dates, bounds, spread registration, original strokes, "
       "simplification, ruling, cancellation passed");
  return 0;
}
