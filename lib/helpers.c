#include "defaults.c"
#include "mime.c"
#include "response_code.c"
#include <fcntl.h>
#include <netinet/in.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef _cafed_helpers
#define _cafed_helpers 1

#define MIN(a, b) (a) < (b) ? (a) : (b)

struct request {
  char method[7];
  char path[MAXPATHLEN];
  char http_ver[3];
};

struct response_file {
  int fd;
  size_t size;
  char path[MAXPATHLEN];
};

struct response_h {
  short status_code;
  size_t body_size;
  const char *content_type;
};

typedef struct {
  char port[6];
  char root[MAXPATHLEN];
} arguments;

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

static int are_headers_complete(const char *buf, size_t len) {
  for (size_t i = 0; i + 3 < len; i++)
    if (memcmp(buf + i, "\r\n\r\n", 4) == 0)
      return 1;
  return 0;
}

int parse_request(char *req, struct request *r) {
  char *method = strtok(req, " ");
  char *path = strtok(NULL, " "); // TOOD: handle paths longer that MAXPATHLEN
  if (strlen(path) > MAXPATHLEN - 1) {
    return REQ_URI_LONG;
  }
  char *http_ver =
      strtok(NULL, "\r\n"); // TODO: make sure this is a "supported" version.
                            // idk what that means yet
  snprintf(r->method, sizeof r->method, "%s", method);
  snprintf(r->path, sizeof r->path, "%s", path);
  int path_len = strlen(path);
  if (path_len > 1 && path[path_len - 1] == '/')
    r->path[path_len - 1] =
        '\0'; // remove trailing / (TODO: add a trim helper function)
  snprintf(r->http_ver, sizeof r->http_ver, "%s", http_ver);
  return 0;
}

int build_response_head(char *head, size_t maxlen, struct response_h res) {
  const char *status_code_txt = get_code_txt(res.status_code);
  return snprintf(head, maxlen,
                  "HTTP/1.1 %d %s\r\n"
                  "Content-Type: %s\r\n"
                  "Content-Length: %zu\r\n"
                  "Connection: close\r\n"
                  "\r\n",
                  res.status_code, status_code_txt, res.content_type,
                  res.body_size);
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
