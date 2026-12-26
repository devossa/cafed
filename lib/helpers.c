#include "defaults.c"
#include "mime.c"
#include "response_code.c"
#include "types.h"
#include <bits/types/struct_timeval.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#ifndef _cafed_helpers
#define _cafed_helpers 1

int valid_port(char *port) {
  for (int i = 0; port[i] != 0; i++) {
    if (port[i] < '0' || port[1] > '9')
      return 0;
  }

  return atoi(port) < (0x1 << 16);
}

int valid_path(char *path) {
  struct stat buf;
  return stat(path, &buf);
}

int handle_args(int argc, char **argv, arguments *__args) {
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
    case 'p':
      if (*argv == NULL || !valid_port(*argv)) {
        fprintf(stderr, "Unable to parse value for port %s\n", *argv);
        return -1;
      }
      strcpy(__args->port, *argv);
      argv++;
      break;
    case 'r':
      if (*argv == NULL || valid_path(*argv) == -1) {
        fprintf(stderr, "Unable to parse value for root dir %s\n", *argv);
        return -1;
      }
      strcpy(__args->root, *argv);
      argv++;
      break;
    }
  }

  return 0;
}

// Returns the position of the first byte after \r\n\r\n
// Or 0 if the headers aren't completed yet
static size_t headers_complete(const char *buf, size_t len) {
  for (size_t i = 0; i + 3 < len; i++) {
    if (memcmp(buf + i, "\r\n\r\n", 4) == 0)
      return i + 4;
  }
  return 0;
}

static ERRORS is_supported_http_ver(char *http_ver) {
  if (strncasecmp(http_ver, "http/", 5) != 0)
    return -1;
  if (strncmp(http_ver + 5, "1.1", 3) != 0)
    return REQ_UNSUPPORTED_HTTPV;

  return 0;
}

static i8 get_http_method_type(char *method) {
  if (strcmp(method, "GET") == 0)
    return HTTP_GET;
  if (strcmp(method, "HEAD") == 0)
    return HTTP_HEAD;
  if (strcmp(method, "POST") == 0)
    return HTTP_POST;

  return -1;
}

int build_response_head(char *head, size_t maxlen, struct response_h res) {
  const char *status_code_txt = get_code_txt(res.status_code);
  char last_modified_str[40] = {0};
  struct tm *tm_info = gmtime(&res.last_modified);
  strftime(last_modified_str, 40, "%a, %d %b %Y %H:%M:%S GMT", tm_info);
  char cr[255];
  size_t sent_size = res.file_size;
  if (res.status_code == 206) {
    snprintf(cr, 255, "Content-Range: bytes %zd-%zd/%zu\r\n",
             res.content_range.start, res.content_range.end, res.file_size);
    sent_size = (size_t)(res.content_range.end - res.content_range.start + 1);
  }
  return snprintf(head, maxlen,
                  "HTTP/1.1 %d %s\r\n"
                  "Content-Type: %s\r\n"
                  "Content-Length: %zu\r\n"
                  "Last-Modified: %s\r\n" // TODO: Only add this when requested
                  "Accept-Ranges: bytes\r\n"
                  "%s"
                  "Connection: %s\r\n"
                  "\r\n",
                  res.status_code, status_code_txt, res.content_type, sent_size,
                  last_modified_str, res.status_code == 206 ? cr : "",
                  res.should_keep_alive ? "keep-alive" : "close");
}

struct response_file getFileFromPath(char *path) {
  struct response_file file = {
      .fd = -1, .path = "", .last_modified = 0, .size = 0};
  if (strlen(path) > MAXPATHLEN) {
    fprintf(stderr, "Path too long: %s\n", path);
    return file;
  }

  if (strstr(path, "..") != NULL) {
    fprintf(stderr, "../ not supported: %s\n", path);
    return file;
  }

  strcpy(file.path, path);

  file.fd = open(file.path, O_RDONLY);
  if (file.fd == -1)
    return file;
  struct stat file_stat;
  fstat(file.fd, &file_stat);

  if (S_ISDIR(file_stat.st_mode)) {
    char index[MAXPATHLEN]; // TODO: make sure it doesn't overflow
    int pathlen = strlen(path);
    if (path[pathlen - 1] == '/') {
      path[pathlen - 1] = '\0';
      pathlen--;
    }
    strcpy(index, path);
    strcpy(index + strlen(path), "/index.html");
    return getFileFromPath(index);
  }
  if (!S_ISREG(file_stat.st_mode)) {
    file.fd = -1;
    file.size = 0;
    return file;
  }

  file.size = file_stat.st_size;
  file.last_modified = file_stat.st_mtime;
  return file;
}

void *get_in_addr(struct sockaddr *sa) {
  if (sa->sa_family == AF_INET) {
    return &(((struct sockaddr_in *)sa)->sin_addr);
  }
  return &(((struct sockaddr_in6 *)sa)->sin6_addr);
}

ssize_t get_chunk_size(char *str) {
  char c;
  u8 i = 0;
  ssize_t hex = 0;
  while ((c = str[i]) != '\0') {
    if ((c == '\r') || (c == '\n') || (c == ';'))
      break;

    if ((c >= '0') & (c <= '9'))
      hex = hex * 16 + (c - '0');
    else if ((c >= 'A') & (c <= 'F'))
      hex = hex * 16 + (c - 'A' + 0xA);
    else if ((c >= 'a') & (c <= 'f'))
      hex = hex * 16 + (c - 'a' + 0xA);
    else
      return -1;
    i++;
  }

  return i == 0 ? -1 : hex;
}

#endif
