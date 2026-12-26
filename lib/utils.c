#include "types.h"
#include <limits.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#ifndef cafed_utils_c
#define cafed_utils_c 1

// Finds the position of `needle` in `haystack`.
// Returns -1 if not found.
ssize_t len_until(char *haystack, const char *needle, size_t needle_len) {
  ssize_t i = 0;
  // Making sure the haystack is longer than the needle
  for (size_t j = 0; j < needle_len; j++) {
    if (haystack[j] == '\0')
      return -1;
  }
  while (haystack[i + needle_len - 1] != '\0') {
    if (strncmp(haystack + i, needle, needle_len) == 0) {
      return i;
    }
    i++;
  }
  return -1;
}

ssize_t to_size_t(char *str) {
  ssize_t sz = 0;
  u8 i = 0;
  for (i = 0; str[i] != '\0'; i++) {
    if (str[i] < '0' || str[i] > '9')
      return -1;
    if (sz >= SSIZE_MAX / 10)
      return -1;
    sz = sz * 10 + (str[i] - '0');
  }

  return i == 0 ? -1 : sz;
}

// Returns a `struct range` based on `char *__range`
// Mutates the input variable value
struct range parse_range(char *__range) {
  struct range r = {
      .start = -1,
      .end = -1,
  };
  ssize_t delimiter_pos = len_until(__range, "-", 1);
  size_t len = strlen(__range);

  if (delimiter_pos != -1) {
    __range[delimiter_pos] = '\0';
    r.start = to_size_t(__range);
    r.end = to_size_t(__range + delimiter_pos + 1);
    if (delimiter_pos != 0 && delimiter_pos != (ssize_t)len - 1 &&
        (r.start < 0 || r.end < 0)) {
      r.start = -1;
      r.end = -1;
    }
  }
  return r;
}

#endif
