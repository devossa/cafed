#include "lib/mime.c"
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define MAXPATHLEN 255
#define STATIC "static"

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
  char *content_type;
};

void parse_request(char *req, struct request *r) {
  char *method = strtok(req, " ");
  char *path = strtok(NULL, " "); // gotta handle paths longer that MAXPATHLEN
  char *http_ver = strtok(NULL, "\r\n");
  snprintf(r->method, sizeof r->method, "%s", method);
  snprintf(r->path, sizeof r->path, "%s", path);
  int path_len = strlen(path);
  if (path_len > 1 && path[path_len - 1] == '/')
    r->path[path_len - 1] = '\0'; // remove trailing / (TODO: add a trim helper function)
  snprintf(r->http_ver, sizeof r->http_ver, "%s", http_ver);
}

int build_response_head(char *head, size_t maxlen, struct response_h res) {
  return snprintf(head, maxlen,
                  "HTTP/1.1 200 OK\r\n"
                  "Content-Type: %s\r\n"
                  "Content-Length: %zu\r\n"
                  "Connection: close\r\n"
                  "\r\n",
                  res.content_type, res.body_size);
}

void parse_path(char *path, char *buf, size_t len) {
  if (len < strlen(STATIC))
    return;

  strcpy(buf, STATIC);
  char *moved_ptr = buf + strlen(STATIC);
  if (path[0] != '/') {
    moved_ptr[0] = '/';
    return;
  } else if (strlen(path) == 1) {
    strcpy(moved_ptr, "/index.html");
  } else {
    strncpy(moved_ptr, path, len - strlen(STATIC));
  }
}

struct response_file getFileFromPath(char *path) {
  struct response_file file = {.fd = -1, .path= "", .size = 0};

  parse_path(path, file.path, MAXPATHLEN);
  printf("path: %s\n", path);
  printf("file path: %s\n", file.path);
  file.fd = open(file.path, O_RDONLY);
  if (file.fd == -1)
    return file;
  struct stat file_stat;
  fstat(file.fd, &file_stat);

  if (!S_ISREG(file_stat.st_mode)) {
    file.fd = -1;
    file.size = 0;
    return file;
  }

  file.size = file_stat.st_size;
  return file;
}
