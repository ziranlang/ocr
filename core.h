#ifndef ZIRAN_OCR_CORE_H
#define ZIRAN_OCR_CORE_H
#include <stddef.h>
#include <stdint.h>
#define OCR_MAX_WORDS 10000
#define OCR_MAX_BLOCKS 64
#define OCR_MAX_PATHS 5000
#define OCR_MAX_GEOMETRY 2000000

typedef struct {
  const char *text;
  int x, y, w, h;
  double conf;
} OcrWord;

typedef struct {
  char date[11];
  int x, y, w, h;
  size_t anchor;
  int header_x, header_y, header_w, header_h;
} OcrBlock;

typedef int (*OcrPathSink)(void *, const char *);
int ocr_iso_date(const char *, char[11]);
int ocr_rotate(const uint8_t *, int, int, int, uint8_t *);
int ocr_blocks(const OcrWord *, size_t, int, int, OcrBlock *, size_t *);
/* Sink strings borrowed. Discard all emitted geometry if return is zero. */
int ocr_trace(const uint8_t *, int, int, int, int, int, int, OcrPathSink, void *);
#endif
