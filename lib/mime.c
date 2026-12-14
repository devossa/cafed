#include <stdio.h>
#include <string.h>

#ifndef _mimec
#define _mimec 1

struct mime {
  const char *ext;
  const char *type;
};

static const struct mime mime_types[] = {
    {"html", "text/html; charset=utf-8"},
    {"htm", "text/html; charset=utf-8"},
    {"css", "text/css; charset=utf-8"},
    {"js", "text/javascript; charset=utf-8"},
    {"json", "application/json"},
    {"txt", "text/plain; charset=utf-8"},
    {"xml", "application/xml"},
    {"svg", "image/svg+xml"},
    {"png", "image/png"},
    {"jpg", "image/jpeg"},
    {"jpeg", "image/jpeg"},
    {"gif", "image/gif"},
    {"webp", "image/webp"},
    {"ico", "image/x-icon"},
    {"woff2", "font/woff2"},
    {"pdf", "application/pdf"},
    {"mp4", "video/mp4"},
    {"wasm", "application/wasm"},
};

const char *get_mime(char *path) {
  static int len = sizeof(mime_types) / sizeof(struct mime);
  const char *dot = strrchr(path, '.'); // last '.' in the path
  const char *slash = strrchr(path, '/');

  if (dot != NULL && slash != NULL && dot > slash) {
    for (int i = 0; i < len; i++) {
      if (strcmp(dot + 1, mime_types[i].ext) == 0)
        return mime_types[i].type;
    }
  }
  return "application/octet-stream";
}
#endif
