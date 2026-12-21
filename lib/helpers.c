#include "defaults.c"
#include "mime.c"
#include "response_code.c"
#include "types.h"
#include <fcntl.h>
#include <netinet/in.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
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
  for (size_t i = 0; i + 3 < len; i++)
    if (memcmp(buf + i, "\r\n\r\n", 4) == 0)
      return i + 4;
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

ssize_t to_size_t(char *str) {
  ssize_t sz = 0;
  for (u8 i = 0; str[i] != '\0'; i++) {
    if (str[i] < '0' || str[i] > '9') {
      return -1;
    }
    sz = sz * 10 + (str[i] - '0');
  }

  return sz;
}

// Returns 0 when success
// Doesn't mutate the original `req`
i8 parse_request(char *req, struct request *r, size_t limit) {
  memset(r, 0, sizeof(struct request));
  if (limit >= MAXREQLEN) {
    return REQ_HEADER_LONG;
  }
  char *reqptr, *subreqptr, req_copy[MAXREQLEN];
  // This way even if the there's a part of the (or the whole) body in the buff
  // we don't parse it
  memcpy(req_copy, req, limit);
  req_copy[limit] = '\0';
  char *method = strtok_r(req_copy, " ", &reqptr);
  char *path =
      strtok_r(NULL, " ", &reqptr); // TOOD: handle paths longer that MAXPATHLEN
  if (method == NULL || path == NULL) {
    return -1;
  }
  if (strlen(path) > MAXPATHLEN - 1) {
    return REQ_URI_LONG;
  }
  char *http_ver =
      strtok_r(NULL, "\r\n", &reqptr); // TODO: make sure this is a "supported"
  r->method = get_http_method_type(method);
  if ((int)r->method == -1) {
    return -1;
  }
  snprintf(r->path, sizeof r->path, "%s", path);
  int path_len = strlen(path);
  if (path_len > 1 && path[path_len - 1] == '/')
    r->path[path_len - 1] =
        '\0'; // remove trailing / (TODO: add a trim helper function)
  // version. idk what that means yet
  if (http_ver == NULL) {
    return -1;
  }
  i8 httpv_supported = is_supported_http_ver(http_ver);
  if (httpv_supported != 0)
    return httpv_supported;
  snprintf(r->http_ver, sizeof r->http_ver, "%s", http_ver);

  for (;;) {
    char *header = strtok_r(NULL, "\r\n", &reqptr);
    // int strl = strlen(header);
    if (header == NULL)
      break;
    if (strlen(header) >= MAXREQHLEN) {
      // TODO: maybe write to warning/info log somewhere
      continue;
    }
    subreqptr = NULL;
    // This basically puts the ptr to the rest of the char* in subreqptr (and
    // replaces the delim in header with \0)
    // I'm glad i decided to try strtok_r instead of writing small custom logic
    // to avoid having 2 distinct strtok calls
    char *name = strtok_r(header, ":", &subreqptr);

    if (subreqptr[0] == ' ')
      subreqptr++; // To remove the leading space

    // Ugly code but i can't think of another way ...yet
    // usually i'd use switch on the char*
    // but that's not possible in C
    // -- i feel like i'm already getting closer to thinking hardware
    if (strcmp(name, "Host") == 0) {
      strncpy(r->headers.host, subreqptr, MAXREQHLEN);
    } else if (strcmp(name, "User-Agent") == 0) {
      strncpy(r->headers.userAgent, subreqptr, MAXREQHLEN);
    } else if (strcmp(name, "Connection") == 0) {
      r->headers.connection =
          strcmp(subreqptr, "close") == 0 ? CLOSE_CONNECTION : KEEP_ALIVE;
    } else if (strcmp(name, "Accept-Encoding") == 0) {
      strncpy(r->headers.acceptEncoding, subreqptr, MAXREQHLEN);
    } else if (strcmp(name, "Transfer-Encoding") == 0) {
      r->headers.is_chunked = strcmp(subreqptr, "chunked") == 0;
    } else if (strcmp(name, "Content-Length") == 0) {
      r->headers.contentLength = to_size_t(subreqptr);
    }
  }
  return 0;
}

int build_response_head(char *head, size_t maxlen, struct response_h res) {
  const char *status_code_txt = get_code_txt(res.status_code);
  return snprintf(head, maxlen,
                  "HTTP/1.1 %d %s\r\n"
                  "Content-Type: %s\r\n"
                  "Content-Length: %zu\r\n"
                  "Connection: %s\r\n"
                  "\r\n",
                  res.status_code, status_code_txt, res.content_type,
                  res.body_size,
                  res.should_keep_alive ? "keep-alive" : "close");
}

struct response_file getFileFromPath(char *path) {
  struct response_file file = {.fd = -1, .path = "", .size = 0};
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
  return file;
}

void *get_in_addr(struct sockaddr *sa) {
  if (sa->sa_family == AF_INET) {
    return &(((struct sockaddr_in *)sa)->sin_addr);
  }
  return &(((struct sockaddr_in6 *)sa)->sin6_addr);
}

#endif
