#include "core.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int digit(char c) {
  return c >= '0' && c <= '9';
}

int ocr_rotate(const uint8_t *in, int w, int h, int turn, uint8_t *out) {
  if (!in || !out || w < 1 || h < 1 || w > 4096 || h > 4096 ||
      (turn != 0 && turn != 90 && turn != 180 && turn != 270)) {
    return 0;
  }
  int rw = turn == 90 || turn == 270 ? h : w, rh = turn == 90 || turn == 270 ? w : h;
  for (int y = 0; y < rh; y++) {
    for (int x = 0; x < rw; x++) {
      int sx = x, sy = y;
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
      out[(size_t)y * rw + x] = in[(size_t)sy * w + sx];
    }
  }
  return 1;
}

static int valid_date(int y, int m, int d) {
  static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  return y >= 1 && y <= 9999 && m >= 1 && m <= 12 && d >= 1 &&
         d <= days[m - 1] + (m == 2 && y % 4 == 0 && (y % 100 != 0 || y % 400 == 0));
}

int ocr_iso_date(const char *s, char out[11]) {
  if (!s) {
    return 0;
  }
  size_t n = strlen(s);
  for (size_t i = 0; i + 10 <= n; i++) {
    const char *p = s + i;
    if ((i && digit(s[i - 1])) || (i + 10 < n && digit(p[10]))) {
      continue;
    }
    if (!digit(p[0]) || !digit(p[1]) || !digit(p[2]) || !digit(p[3]) || p[4] != '-' ||
        !digit(p[5]) || !digit(p[6]) || p[7] != '-' || !digit(p[8]) || !digit(p[9])) {
      continue;
    }
    int y = (p[0] - 48) * 1000 + (p[1] - 48) * 100 + (p[2] - 48) * 10 + p[3] - 48;
    int m = (p[5] - 48) * 10 + p[6] - 48, d = (p[8] - 48) * 10 + p[9] - 48;
    if (!valid_date(y, m, d)) {
      continue;
    }
    memcpy(out, p, 10);
    out[10] = 0;
    return 1;
  }
  return 0;
}

static int named(const char *text, const char *name, int comma) {
  if (!text) {
    return 0;
  }
  while (*name) {
    char ch = *text++;
    if (ch >= 'A' && ch <= 'Z') {
      ch += 'a' - 'A';
    }
    if (ch != *name++) {
      return 0;
    }
  }
  return !*text || (comma && text[0] == ',' && !text[1]);
}

static int decimal(const char *s, int low, int high) {
  if (!s) {
    return -1;
  }
  int n = 0, value = 0;
  while (digit(*s) && n < high) {
    value = value * 10 + *s++ - '0';
    n++;
  }
  return !*s && n >= low ? value : -1;
}

/* Tesseract words remain in reading order. Never join different baselines or
 * jump across a large gap to manufacture a heading from unrelated text. */
static int adjacent(const OcrWord *a, const OcrWord *b) {
  int height = a->h > b->h ? a->h : b->h;
  int gap = b->x - a->x - a->w;
  return gap >= -height / 4 && gap <= height * 2 &&
         abs((a->y + a->h) - (b->y + b->h)) <= (height + 1) / 2;
}

static int weekday_number(const char *text) {
  static const char *names[] = {"sunday",   "monday", "tuesday", "wednesday",
                                "thursday", "friday", "saturday"};
  for (int i = 0; i < 7; i++) {
    if (named(text, names[i], 1)) {
      return i;
    }
  }
  return -1;
}

static size_t english_heading(const OcrWord *v, size_t n, char date[11]) {
  static const char *months[] = {"january",   "february", "march",    "april",
                                 "may",       "june",     "july",     "august",
                                 "september", "october",  "november", "december"};
  int weekday = weekday_number(v[0].text);
  size_t first = 0;
  if (weekday >= 0) {
    first = 1;
  }
  if (n < first + 3) {
    return 0;
  }
  for (size_t i = 1; i < first + 3; i++) {
    if (!adjacent(&v[i - 1], &v[i])) {
      return 0;
    }
  }
  int day = decimal(v[first].text, 1, 2), year = decimal(v[first + 2].text, 4, 4),
      month = 0;
  for (int i = 0; i < 12; i++) {
    if (named(v[first + 1].text, months[i], 0)) {
      month = i + 1;
    }
  }
  if (!valid_date(year, month, day)) {
    return 0;
  }
  if (weekday >= 0) {
    static const int offset[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    int y = year - (month < 3);
    if ((y + y / 4 - y / 100 + y / 400 + offset[month - 1] + day) % 7 != weekday) {
      return 0;
    }
  }
  date[0] = '0' + year / 1000;
  date[1] = '0' + year / 100 % 10;
  date[2] = '0' + year / 10 % 10;
  date[3] = '0' + year % 10;
  date[4] = '-';
  date[5] = '0' + month / 10;
  date[6] = '0' + month % 10;
  date[7] = '-';
  date[8] = '0' + day / 10;
  date[9] = '0' + day % 10;
  date[10] = 0;
  return first + 3;
}

int ocr_blocks(const OcrWord *words, size_t n, int w, int h, OcrBlock *out,
               size_t *count) {
  if (!words || !out || !count || n > OCR_MAX_WORDS || w < 1 || h < 1 || w > 4096 ||
      h > 4096) {
    return 0;
  }
  *count = 0;
  /* Validate every box before considering multiword dates. */
  for (size_t i = 0; i < n; i++) {
    const OcrWord *v = &words[i];
    if (!isfinite(v->conf) || v->conf < 0 || v->x < 0 || v->y < 0 || v->w < 1 ||
        v->h < 1 || v->x > w - v->w || v->y > h - v->h) {
      return 0;
    }
  }
  for (size_t i = 0; i < n; i++) {
    const OcrWord *v = &words[i];
    char date[11];
    /* A rejected weekday heading must not be retried without its weekday. */
    int suffix =
        i && weekday_number(words[i - 1].text) >= 0 && adjacent(&words[i - 1], v);
    size_t length = ocr_iso_date(v->text, date) ? 1
                    : suffix                    ? 0
                                                : english_heading(v, n - i, date);
    if (!length) {
      continue;
    }
    if (*count == OCR_MAX_BLOCKS) {
      return 0;
    }
    int left = v->x, top = v->y, right = v->x + v->w, bottom = v->y + v->h;
    for (size_t j = 1; j < length; j++) {
      const OcrWord *token = &v[j];
      if (token->x < left) {
        left = token->x;
      }
      if (token->y < top) {
        top = token->y;
      }
      if (token->x + token->w > right) {
        right = token->x + token->w;
      }
      if (token->y + token->h > bottom) {
        bottom = token->y + token->h;
      }
    }
    OcrBlock b = {.x = 0,
                  .y = bottom,
                  .w = w,
                  .h = h - bottom,
                  .anchor = i,
                  .header_x = left,
                  .header_y = top,
                  .header_w = right - left,
                  .header_h = bottom - top};
    memcpy(b.date, date, 11);
    out[(*count)++] = b;
    i += length - 1;
  }
  for (size_t i = 1; i < *count; i++) {
    OcrBlock b = out[i];
    size_t j = i;
    while (j &&
           (out[j - 1].header_y > b.header_y ||
            (out[j - 1].header_y == b.header_y && out[j - 1].header_x > b.header_x))) {
      out[j] = out[j - 1];
      j--;
    }
    out[j] = b;
  }
  for (size_t i = 0; i < *count; i++) {
    OcrBlock *b = &out[i];
    int cx = b->header_x + b->header_w / 2;
    for (size_t j = 0; j < *count; j++) {
      if (i != j) {
        const OcrBlock *o = &out[j];
        int ox = o->header_x + o->header_w / 2;
        int height = o->header_h > b->header_h ? o->header_h : b->header_h;
        if (abs((o->header_y + o->header_h) - (b->header_y + b->header_h)) <=
            (height + 1) / 2) {
          int mid = (cx + ox) / 2;
          if (ox > cx && mid < b->x + b->w) {
            b->w = mid - b->x;
          } else if (ox < cx && mid > b->x) {
            b->w -= mid - b->x;
            b->x = mid;
          }
        }
      }
    }
    for (size_t j = 0; j < *count; j++) {
      const OcrBlock *o = &out[j];
      int ox = o->header_x + o->header_w / 2;
      if (o->header_y >= b->y && ox >= b->x && ox < b->x + b->w &&
          o->header_y < b->y + b->h) {
        b->h = o->header_y - b->y;
      }
    }
    if (b->w < 1 || b->h < 1) {
      return 0;
    }
  }
  return 1;
}

/* Zhang–Suen thinning. Every border pixel stays white. */
static int thin(uint8_t *m, uint8_t *drop, int w, int h) {
  for (int iteration = 0; iteration < 256; iteration++) {
    int changed = 0;
    for (int pass = 0; pass < 2; pass++) {
      memset(drop, 0, (size_t)w * h);
      for (int y = 1; y < h - 1; y++) {
        for (int x = 1; x < w - 1; x++) {
          int k = y * w + x;
          if (!m[k]) {
            continue;
          }
          int p[] = {m[k - w], m[k - w + 1], m[k + 1], m[k + w + 1],
                     m[k + w], m[k + w - 1], m[k - 1], m[k - w - 1]};
          int sum = 0, trans = 0;
          for (int i = 0; i < 8; i++) {
            sum += p[i];
            trans += !p[i] && p[(i + 1) % 8];
          }
          if (sum < 2 || sum > 6 || trans != 1) {
            continue;
          }
          if (!pass ? ((p[0] && p[2] && p[4]) || (p[2] && p[4] && p[6]))
                    : ((p[0] && p[2] && p[6]) || (p[0] && p[4] && p[6]))) {
            continue;
          }
          drop[k] = 1;
          changed = 1;
        }
      }
      for (int k = 0; k < w * h; k++) {
        if (drop[k]) {
          m[k] = 0;
        }
      }
    }
    if (!changed) {
      return 1;
    }
  }
  return 0;
}

static const int dx[] = {0, 1, 1, 1, 0, -1, -1, -1}, dy[] = {-1, -1, 0, 1, 1, 1, 0, -1};

static int neighbor(const uint8_t *m, int w, int p, int d) {
  int q = p + dy[d] * w + dx[d];
  if (!m[q]) {
    return 0;
  }
  if (dx[d] && dy[d] && (m[p + dx[d]] || m[p + dy[d] * w])) {
    return 0;
  }
  return 1;
}

static int degree(const uint8_t *m, int w, int p) {
  int n = 0;
  for (int d = 0; d < 8; d++) {
    n += neighbor(m, w, p, d);
  }
  return n;
}

int ocr_trace(const uint8_t *gray, int width, int height, int x, int y, int cw, int ch,
              OcrPathSink sink, void *host) {
  if (!gray || !sink || width < 1 || height < 1 || width > 4096 || height > 4096 ||
      x < 0 || y < 0 || cw < 1 || ch < 1 || x > width - cw || y > height - ch ||
      (size_t)cw * ch > 4194304) {
    return 0;
  }
  int w = cw + 2, h = ch + 2;
  size_t size = (size_t)w * h;
  uint8_t *m = calloc(size, 1), *temp = calloc(size, 1), *seen = calloc(size, 1);
  char *path = malloc(131072);
  int okay = 0;
  if (!m || !temp || !seen || !path) {
    goto done;
  }
  size_t hist[256] = {0}, total = (size_t)cw * ch, n = 0;
  double sum = 0, best = -1, bg = 0;
  int threshold = 0;
  for (int j = 0; j < ch; j++) {
    for (int i = 0; i < cw; i++) {
      hist[gray[(size_t)(y + j) * width + x + i]]++;
    }
  }
  for (int i = 0; i < 256; i++) {
    sum += (double)i * hist[i];
  }
  for (int i = 0; i < 255; i++) {
    n += hist[i];
    bg += (double)i * hist[i];
    if (!n || n == total) {
      continue;
    }
    double delta = bg / n - (sum - bg) / (total - n),
           v = (double)n * (total - n) * delta * delta;
    if (v > best) {
      best = v;
      threshold = i;
    }
  }
  if (best < 0) {
    okay = 1;
    goto done;
  }
  for (int j = 0; j < ch; j++) {
    for (int i = 0; i < cw; i++) {
      m[(j + 1) * w + i + 1] = gray[(size_t)(y + j) * width + x + i] <= threshold;
    }
  }
  memcpy(temp, m, size);
  /* Long thin horizontal rules; retain pixels with ink extending across them. */
  for (int j = 1; j <= ch; j++) {
    for (int i = 1; i <= cw;) {
      if (!m[j * w + i]) {
        i++;
        continue;
      }
      int start = i;
      while (i <= cw && m[j * w + i]) {
        i++;
      }
      if (i - start < cw * 2 / 5 || i - start < 30) {
        continue;
      }
      for (int k = start; k < i; k++) {
        int above = j > 3 && m[(j - 3) * w + k],
            below = j + 3 <= ch && m[(j + 3) * w + k];
        if (!above && !below) {
          temp[j * w + k] = 0;
        }
      }
    }
  }
  memcpy(m, temp, size);
  /* Detect small square checkbox contours before thinning. Only their thin
   * borders are removed; pen strokes crossing a border retain connectivity. */
  for (int j = 4; j < ch - 4; j++) {
    for (int i = 4; i < cw - 4;) {
      if (!m[j * w + i]) {
        i++;
        continue;
      }
      int start = i;
      while (i <= cw && m[j * w + i]) {
        i++;
      }
      int side = i - start - 1;
      if (side < 6 || side > 64 || j + side + 4 > ch) {
        continue;
      }
      int end = start + side, bottom = j + side, matches = 0;
      for (int k = 0; k <= side; k++) {
        matches += !!m[j * w + start + k];
        matches += !!m[bottom * w + start + k];
        matches += !!m[(j + k) * w + start];
        matches += !!m[(j + k) * w + end];
      }
      if (matches < 4 * (side + 1) * .95) {
        continue;
      }
      for (int k = 0; k <= side; k++) {
        int xx = start + k, yy = j + k;
        if (!(m[(j - 3) * w + xx] && m[(j + 3) * w + xx])) {
          temp[j * w + xx] = 0;
        }
        if (!(m[(bottom - 3) * w + xx] && m[(bottom + 3) * w + xx])) {
          temp[bottom * w + xx] = 0;
        }
        if (!(m[yy * w + start - 3] && m[yy * w + start + 3])) {
          temp[yy * w + start] = 0;
        }
        if (!(m[yy * w + end - 3] && m[yy * w + end + 3])) {
          temp[yy * w + end] = 0;
        }
      }
    }
  }
  memcpy(m, temp, size);
  if (!thin(m, temp, w, h)) {
    goto done;
  }
  size_t paths = 0, characters = 0;
  for (int pass = 0; pass < 2; pass++) {
    for (int j = 1; j <= ch; j++) {
      for (int i = 1; i <= cw; i++) {
        int start = j * w + i;
        if (!m[start]) {
          continue;
        }
        int deg = degree(m, w, start);
        if (!pass && deg == 2) {
          continue;
        }
        if (!deg && !seen[start]) {
          seen[start] = 255;
          int len = snprintf(path, 131072, "M%d %dL%d %d", i - 1, j - 1, i - 1, j - 1);
          if (++paths > OCR_MAX_PATHS ||
              (characters += (size_t)len) > OCR_MAX_GEOMETRY || !sink(host, path)) {
            goto done;
          }
        }
        for (int d = 0; d < 8; d++) {
          if ((seen[start] & (1 << d)) || !neighbor(m, w, start, d)) {
            continue;
          }
          int p = start, dir = d;
          size_t len = (size_t)snprintf(path, 131072, "M%d %d", i - 1, j - 1);
          for (;;) {
            seen[p] |= 1 << dir;
            int q = p + dy[dir] * w + dx[dir];
            seen[q] |= 1 << ((dir + 4) % 8);
            int next = -1;
            if (degree(m, w, q) == 2 && q != start) {
              for (int nd = 0; nd < 8; nd++) {
                if (!(seen[q] & (1 << nd)) && neighbor(m, w, q, nd)) {
                  next = nd;
                  break;
                }
              }
            }
            /* Exact collinear simplification; each vertex belongs to the original ink.
             */
            if (next != dir || next < 0) {
              if (len + 40 >= 131072) {
                goto done;
              }
              len += (size_t)snprintf(path + len, 131072 - len, "L%d %d", q % w - 1,
                                      q / w - 1);
            }
            p = q;
            if (next < 0) {
              break;
            }
            dir = next;
          }
          if (++paths > OCR_MAX_PATHS || (characters += len) > OCR_MAX_GEOMETRY ||
              !sink(host, path)) {
            goto done;
          }
        }
      }
    }
  }
  okay = 1;
done:
  free(m);
  free(temp);
  free(seen);
  free(path);
  return okay;
}
