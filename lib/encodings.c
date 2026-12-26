#include "types.h"
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#ifndef _cafed_encodingsc
#define _cafed_encodingsc 1

// TODO: make my own gzip lib maybe ?
static const char *encoding_types[] = {"chunked", "gzip", "deflate"};

bool is_encoding_supported(char *encoding, size_t encoding_len) {
  u8 i = 0;
  u8 len = sizeof(encoding_types) / sizeof(encoding_types[0]);

  while (i < len) {
    if (strncasecmp(encoding, encoding_types[i], encoding_len) == 0)
      return true;
    i++;
  }

  return false;
}

#endif
