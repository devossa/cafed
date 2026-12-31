#include "globals.c"
#include "types.h"
#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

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

// `*str` should dynamically allocated
ssize_t trim_left_char(char *str, size_t len) {
  size_t i = 0;
  while (i < len && str[i] != '\0' && str[i] == ' ')
    i++;

  if (i < len && i != 0 && str[i] != '\0') {
    memmove(str, str + i, len - i);
    memset(str + len - i, 0, i);
    return len - i;
  }
  return len;
}

// `*str` should dynamically allocated
ssize_t trim_right_char(char *str, size_t len, char needle) {
  size_t i = len - 1;
  if (needle == 0)
    needle = ' ';
  while (i > 0 && str[i] == needle)
    i--;

  if (i < len - 1)
    memset(str + i + 1, 0, len - i);

  return i + 1;
}

// `*str` should dynamically allocated
ssize_t trim_char(char *str, size_t len) {
  ssize_t l = trim_left_char(str, len);
  return trim_right_char(str, l, 0);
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

// Just realised that `static` doesn't really matter if you include .c files
static void sort_dirents(struct dir_child *entries, i8 len) {
  for (i8 i = 1; i < len; i++) {
    for (i8 j = 0; j < i; j++) {
      if (strcmp(entries[i].name, entries[j].name) < 0) {
        struct dir_child tmp = entries[i];
        entries[i] = entries[j];
        entries[j] = tmp;
      }
    }
  }
}

// Walks a directory and puts the children in `*children`
// for up to 127 child.
// Returns the number of children or -1 on error
i8 walk_dir(char path[256], struct dir_child **children, i8 initial_size) {
  DIR *directory = opendir(path);
  if (directory == NULL)
    return -1;

  i8 num = 0;
  struct dirent *child;
  while (num < SCHAR_MAX && (child = readdir(directory)) != NULL) {
    if (strcmp(child->d_name, ".") == 0) // wouldn't work on parent
      continue;
    if (strcmp(child->d_name, "..") == 0 && strcmp(path, args.root) == 0)
      continue;
    if ((num + 1) % initial_size == 0) {
      struct dir_child *success = realloc(
          *children, sizeof(struct dir_child) * (num + initial_size + 1));
      if (success == NULL)
        break;
      *children = success;
    }
    struct dir_child dc;
    strncpy(dc.name, child->d_name, 256);
    dc.is_dir = child->d_type == DT_DIR;
    (*children)[num] = dc;
    num++;
  }
  closedir(directory);
  sort_dirents(*children, num);

  return num;
}

// Loads a file content into a malloc'd (or NULL) buffer.
// Should be free'd after consumption
// Returns the file size or -1 on error
ssize_t load_file(const char *path, char **buf) {
  int fd = open(path, O_RDONLY);
  if (fd == -1) {
    return -1;
  }

  struct stat file_stat;
  fstat(fd, &file_stat);

  *buf = realloc(*buf, file_stat.st_size);
  if (*buf == NULL)
    return -1;
  ssize_t total_read = 0;
  char *tmp = malloc(file_stat.st_size);
  memset(tmp, 0, file_stat.st_size);
  while (total_read < file_stat.st_size) {
    ssize_t it_read = read(fd, tmp + total_read, file_stat.st_size);
    if (it_read == -1) {
      total_read = -1;
      goto clean;
    }

    memcpy(*buf + total_read, tmp, it_read);
    total_read += it_read;
  }

clean:
  free(tmp);
  close(fd);
  return total_read;
}

void ps(const char *buf, size_t l) {
  size_t i = 0;
  while (i < l) {
    putchar(buf[i]);
    i++;
  }
  putchar(10);
}

// Replaces `__n` occurences of `needle` with `replacement`
// in the malloc'd `buf`.
// Replace every occurence if `__n` == 0.
// Returns the new `buf` size or -1 on error
ssize_t buf_replace(char **buf, size_t __max, const char *needle,
                    const char *replacement, size_t len, u8 __n) {
  size_t cursor = 0;
  size_t local_max = __max;
  u8 i = 0;
  size_t needle_len = strlen(needle);
  while (cursor + needle_len < __max && (__n == 0 || i < __n)) {
    // Check index=[0] first to avoid comparing the whole string everytime
    if ((*buf)[cursor] == needle[0] &&
        strncmp(*buf + cursor, needle, needle_len) == 0) {
      local_max += len - needle_len;
      if (local_max > __max)
        *buf = realloc(*buf, local_max);

      if (*buf == NULL)
        return -1;

      // Shift existing data
      memmove(*buf + cursor + len, *buf + cursor + needle_len,
              __max - cursor - needle_len);
      // Inserting the replacement data
      memcpy(*buf + cursor, replacement, len);
      i++;
      cursor += len;
    } else
      cursor++;
  }
  return local_max;
}

#endif
