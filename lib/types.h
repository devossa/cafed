#include "defaults.c"
#include <sys/types.h>
#include <stdbool.h>

#ifndef _cafed_types
#define _cafed_types 1

#define MIN(a, b) (a) < (b) ? (a) : (b)

// ERRORS (should add more as i go)
typedef enum { REQ_URI_LONG, REQ_HEADER_LONG } ERRORS;

typedef enum {
  KEEP_ALIVE,
  CLOSE_CONNECTION,
} connection_type;

struct request_headers { // List of all supported headers
  char userAgent[MAXREQHLEN];
  char host[MAXREQHLEN];
  connection_type connection;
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
  const bool should_keep_alive;
};

typedef struct {
  char port[6];
  char root[MAXPATHLEN];
} arguments;

#endif
