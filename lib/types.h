#include "defaults.c"
#include <sys/types.h>

#ifndef _cafed_types
#define _cafed_types 1

#define MIN(a, b) (a) < (b) ? (a) : (b)

struct request_headers { // List of all supported headers
  char userAgent[MAXREQHLEN];
  char host[MAXREQHLEN];
  char connection[MAXREQHLEN];
  char acceptEncoding[MAXREQHLEN]; // TODO: make my own gzip lib maybe ?
};

struct request {
  char method[7];
  char path[MAXPATHLEN];
  char http_ver[3];
  struct request_headers headers;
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

#endif
