#include <stdio.h>
#include <string.h>
#ifndef cafed_utils_c
#define cafed_utils_c 1

ssize_t len_until(char *haystack, const char *needle, size_t needle_len) {
  ssize_t i = 0;
  // Making sure the haystack is longer than the needle
  for (size_t j = 0; j < needle_len; j++) {
    if (haystack[j] == '\0')
      return -1;
  }
  while (haystack[i+needle_len-1] != '\0') {
    if (strncmp(haystack+i, needle, needle_len) == 0) {
      return i;
    }
    i++;
  }
  return -1;
}

#endif
