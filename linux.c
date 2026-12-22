#define _POSIX_C_SOURCE 200809L
#include "services.h"
#include "geometry.h"
#include "numeric_text.h"
#include "zx/heap.h"
#include "../json/host.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

typedef struct {
  pid_t pid;
  int pipe, job, state;
  char directory[80], path[96], *output;
  size_t length;
  time_t started;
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

static void cleanup(Ocr *o) {
  if (o->pid > 0) {
    kill(o->pid, SIGTERM);
    while (waitpid(o->pid, NULL, 0) < 0 && errno == EINTR) {
    }
  }
  o->pid = 0;
  if (o->pipe >= 0) {
    close(o->pipe);
  }
  o->pipe = -1;
  if (o->path[0]) {
    unlink(o->path);
  }
  if (o->directory[0]) {
    rmdir(o->directory);
  }
  o->path[0] = o->directory[0] = 0;
}

static void clear(Ocr *o) {
  cleanup(o);
  free(o->output);
  o->output = NULL;
  o->length = 0;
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
  const char *state = o->state == 1   ? "working"
                      : o->state == 2 ? "done"
                      : o->state == 3 ? "error"
                                      : "idle";
  ZxValue keys[] = {zx_utf8(r, "state"), zx_utf8(r, "job"), zx_utf8(r, "reason")};
  ZxValue values[] = {zx_utf8(r, state), zx_number(o->job),
                      zx_utf8(r, o->reason ? o->reason : "")};
  ZxValue result = zx_object(r, keys, values, 3);
  if (o->state == 2) {
    ZxValue words = zx_array(r, NULL, 0);
    char *copy = strdup(o->output ? o->output : "");
    char *text = calloc(o->length + 1, 1);
    size_t textlen = 0;
    int lastblock = -1, lastpar = -1, lastline = -1;
    if (!copy || !text) {
      free(copy);
      free(text);
      o->state = 3;
      o->reason = "memory";
      return status(r, o);
    }
    char *save = NULL, *row = strtok_r(copy, "\n", &save);
    size_t count = 0;
    while ((row = strtok_r(NULL, "\n", &save)) && count < 10000) {
      char *cols[12];
      size_t n = 0;
      cols[n++] = row;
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
      double conf = ascii_strtod(cols[10], NULL);
      if (x < 0 || y < 0 || w <= 0 || h <= 0 || !isfinite(conf) || conf < 0 ||
          conf > 100) {
        continue;
      }
      if (textlen) {
        text[textlen++] =
            block != lastblock || par != lastpar || line != lastline ? '\n' : ' ';
      }
      size_t len = strlen(cols[11]);
      memcpy(text + textlen, cols[11], len);
      textlen += len;
      text[textlen] = 0;
      lastblock = block;
      lastpar = par;
      lastline = line;
      ZxValue k[] = {zx_utf8(r, "text"), zx_utf8(r, "x"), zx_utf8(r, "y"),
                     zx_utf8(r, "w"),    zx_utf8(r, "h"), zx_utf8(r, "conf")};
      ZxValue v[] = {zx_utf8(r, cols[11]), zx_number(x), zx_number(y),
                     zx_number(w),         zx_number(h), zx_number(conf)};
      zx_set(r, words, zx_number(count++), zx_object(r, k, v, 6));
    }
    zx_set(r, result, zx_utf8(r, "text"), zx_utf8(r, text));
    zx_set(r, result, zx_utf8(r, "words"), words);
    free(text);
    free(copy);
  }
  return ocr_wire(r, result);
}

static uint32_t u32(const unsigned char *p) {
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 |
         (uint32_t)p[3] << 24;
}

static const char *recognize(ZxRuntime *r, Ocr *o, ZxValue input) {
  ZxValue image = field(r, input, "image"), rotation = field(r, input, "rotation");
  if (image.type != ZX_NUMBER || image.number < 1 || image.number > 2147483647 ||
      floor(image.number) != image.number) {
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
  strcpy(o->directory, "/tmp/ziran-ocr-XXXXXX");
  if (!mkdtemp(o->directory)) {
    return "data";
  }
  snprintf(o->path, sizeof o->path, "%s/frame.pgm", o->directory);
  int fd = open(o->path, O_CREAT | O_EXCL | O_WRONLY, 0600);
  if (fd < 0) {
    return "data";
  }
  FILE *f = fdopen(fd, "wb");
  if (!f) {
    close(fd);
    return "data";
  }
  uint32_t rw = turn == 90 || turn == 270 ? h : w,
           rh = turn == 90 || turn == 270 ? w : h;
  int okay = fprintf(f, "P5\n%u %u\n255\n", rw, rh) > 0;
  unsigned char *row = malloc(rw);
  if (!row) {
    fclose(f);
    return "memory";
  }
  for (uint32_t y = 0; y < rh && okay; y++) {
    for (uint32_t x = 0; x < rw; x++) {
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
      row[x] = bytes[8 + (size_t)sy * w + sx];
    }
    okay = fwrite(row, 1, rw, f) == rw;
  }
  free(row);
  if (fclose(f) != 0) {
    okay = 0;
  }
  if (!okay) {
    return "data";
  }
  int pipefd[2];
  if (pipe(pipefd) < 0) {
    return "thread";
  }
  pid_t pid = fork();
  if (pid == 0) {
    close(pipefd[0]);
    dup2(pipefd[1], STDOUT_FILENO);
    close(pipefd[1]);
    execlp("tesseract", "tesseract", o->path, "stdout", "--psm", "6", "tsv",
           (char *)NULL);
    _exit(127);
  }
  close(pipefd[1]);
  if (pid < 0) {
    close(pipefd[0]);
    return "thread";
  }
  o->pid = pid;
  o->pipe = pipefd[0];
  fcntl(o->pipe, F_SETFL, fcntl(o->pipe, F_GETFL) | O_NONBLOCK);
  o->output = malloc(4 * 1024 * 1024 + 1);
  if (!o->output) {
    return "memory";
  }
  o->job++;
  o->started = time(NULL);
  o->state = 1;
  return NULL;
}

static void poll_job(Ocr *o) {
  if (o->state != 1) {
    return;
  }
  ssize_t n;
  do {
    n = read(o->pipe, o->output + o->length, 4 * 1024 * 1024 - o->length);
    if (n > 0) {
      o->length += (size_t)n;
    }
  } while (n > 0 && o->length < 4 * 1024 * 1024);
  if (o->length >= 4 * 1024 * 1024 || time(NULL) - o->started > 30) {
    cleanup(o);
    o->state = 3;
    o->reason = "engine";
    return;
  }
  int code = 0;
  pid_t done = waitpid(o->pid, &code, WNOHANG);
  if (done == 0) {
    return;
  }
  if (done > 0) {
    o->pid = 0;
    while ((n = read(o->pipe, o->output + o->length, 4 * 1024 * 1024 - o->length)) >
           0) {
      o->length += (size_t)n;
    }
  }
  o->output[o->length] = 0;
  cleanup(o);
  o->state = done > 0 && WIFEXITED(code) && WEXITSTATUS(code) == 0 ? 2 : 3;
  if (o->state == 3) {
    o->reason = "engine";
  }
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
  if (eq(r, op, "poll")) {
    poll_job(o);
    return status(r, o);
  }
  if (eq(r, op, "recognize")) {
    if (o->state == 1) {
      Ocr busy = {.state = 3, .reason = "busy"};
      return status(r, &busy);
    }
    const char *reason = recognize(r, o, input);
    if (reason) {
      cleanup(o);
      o->state = 3;
      o->reason = reason;
    }
    return status(r, o);
  }
  Ocr error = {.state = 3, .reason = "request"};
  return status(r, &error);
}

static void dispose(void *host) {
  Ocr *o = host;
  clear(o);
  free(o);
}

void zx_ocr_prepare(ZxRuntime *r, void *platform) {
  (void)platform;
  Ocr *o = calloc(1, sizeof *o);
  if (!o) {
    zx_error("cannot allocate OCR service");
  }
  o->pipe = -1;
  zx_register_service(r, "ocr", call, o, dispose);
}
