#include "globals.c"
#include "types.h"
#include "utils.c"
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#ifndef _cafed_config
#define _cafed_config 1

#define PORT "6969"
#define ROOT "www"
#define LINE_LEN 256

int parse_port(char *port) {
  for (int i = 0; port[i] != 0; i++) {
    if (port[i] < '0' || port[1] > '9')
      return 0;
  }

  return atoi(port) < (0x1 << 16);
}

i8 is_valid_file(char *path) {
  struct stat buf;
  int success = stat(path, &buf);
  if (!success)
    return -1;
  return S_ISREG(buf.st_mode) && !S_ISDIR(buf.st_mode);
}

i8 is_valid_dir(char *path) {
  struct stat buf;
  int success = stat(path, &buf);
  if (success == -1)
    return -1;
  return S_ISDIR(buf.st_mode);
}

i8 parse_config_line(char *line, ssize_t len, arguments *__args) {
  size_t cursor = 0, equal_pos = 0;
  char c;
  // First condition will set the value of c.
  // It stops at # or end of string
  while (cursor < (size_t)len && (c = line[cursor]) != '\0' && c != '#') {
    if (c == '=')
      equal_pos = cursor;
    cursor++;
  }
  if (equal_pos == 0)
    return CFG_LINE_INVALID;

  if (cursor < (size_t)len) {
    if (line[cursor] == '#' && cursor > 0)
      len = cursor - 1;
    else
      memset(line + cursor, 0, len - cursor);
  }
  char value[LINE_LEN] = {0};
  memcpy(value, line + equal_pos + 1, len - equal_pos);
  ssize_t trimmed_len = trim_char(value, len - equal_pos);

  if (strncmp(line, "PORT", 4) == 0) {
    memset(__args->port, 0, sizeof(__args->port) - 1);
    memcpy(__args->port, value,
           MIN((size_t)trimmed_len, sizeof(__args->port) - 1));
  } else if (strncmp(line, "ROOT", 4) == 0) {
    memset(__args->root, 0, sizeof(__args->root) - 1);
    memcpy(__args->root, value,
           MIN((size_t)trimmed_len, sizeof(__args->root) - 1));
  }

  return 0;
}

i8 parse_config(char *path, arguments *__args) {
  if (!is_valid_file(path))
    return -1;
  char *file_content = NULL;
  ssize_t file_size = load_file(path, &file_content);
  ssize_t cursor = 0;
  char line[LINE_LEN];
  ssize_t total_read = 0;
  while (total_read < LINE_LEN && cursor < file_size) {
    if (file_content[cursor] != '\n') {
      if (total_read == LINE_LEN - 1) {
        free(file_content);
        return CFG_LINE_LONG;
      }

      line[total_read++] = file_content[cursor];
      cursor++;
      continue;
    }

    if (total_read > 0) {
      parse_config_line(line, total_read, __args);
      memset(line, 0, LINE_LEN);
      total_read = 0;
    }
    cursor++;
  }

  free(file_content);
  if (is_valid_dir(__args->root) <= 0)
    return CFG_ROOT_INVALID;

  return 0;
}

int handle_args(int argc, char **argv, arguments *__args) {
  memset(&args, 0, sizeof(arguments));
  strcpy(__args->port, PORT);
  strcpy(__args->root, ROOT);

  if (argc < 2)
    return 0;

  char arg[MAXARGLEN];
  argv++; // skip the executable itself
  while (*argv != NULL) {
    strcpy(arg, *argv);
    argv++;
    if (arg[0] != '-' || strlen(arg) > 2) {
      fprintf(stderr, "Undefined argument %s", arg);
      return -1;
    }
    switch (arg[1]) {
    case 'c':
      if (*argv == NULL) {
        fprintf(stderr, "Unable to parse path of config file %s\n", *argv);
        return -1;
      }
      i8 success = parse_config(*argv, __args);
      if (success != 0)
        return success;
      break;
    default:
      fprintf(stderr, "unknown argument (%s)\n", arg);
      return -1;
    }
    argv++;
  }

  return 0;
}

#endif
