#include "defaults.c"
#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

#ifndef _cafed_types
#define _cafed_types 1

typedef uint8_t u8;
typedef int8_t i8;
typedef uint16_t u16;
typedef int16_t i16;
typedef uint32_t u32;
typedef int32_t i32;
typedef uint64_t u64;
typedef int64_t i64;

#define MIN(a, b) ((a) < (b) ? (a) : (b))

// ERRORS (should add more as i go)
typedef enum {
  REQ_URI_LONG = 1,     // The URL is longer than the support length
  REQ_HEADER_LONG,      // A header item or the whole request header is too long
  REQ_PATH_LONG,        // The path is too long
  REQ_UNSUPPORTED_PATH, // Unsupported path
  REQ_PATH_DIR,         // The requested path is a directory
  REQ_PATH_NDIR,        // The requested path is not a directory
  REQ_FILE_ERR,         // Couldn't open the file/dir
  REQ_UNSUPPORTED_HTTPV,  // Unsupported HTTP version
  REQ_UNSUPPORTED_ENCODE, // Unsupported encoding type
  REQ_CHUNKED_LAST,       // chunked must be the final transfer coding
  REQ_CHUNKED_CONTLEN,    // Chunked request and content-length set
  REQ_INVALID_CHUNK_SIZE, // Chunk size should a hex value
  REQ_BODY_LARGE,         // Body too large
  REQ_MALFORMED_RANGE,    // Range header doesn't have the correct shape
  CFG_LINE_LONG,          // Config file line too long
  CFG_LINE_INVALID,       // Config line doesn't follow: key=value
  CFG_ROOT_INVALID,       // Root path is not an accessible directory
} ERRORS;

typedef enum {
  KEEP_ALIVE,
  CLOSE_CONNECTION,
} connection_type;

typedef enum { HTTP_GET, HTTP_HEAD, HTTP_POST } http_method;

struct range {
  ssize_t start;
  ssize_t end;
};

struct request_headers { // List of all supported headers
  char userAgent[MAXREQHLEN];
  char host[MAXREQHLEN];
  connection_type connection;
  char acceptEncoding[MAXREQHLEN];
  bool is_chunked;
  ssize_t contentLength;
  time_t if_modified_since;
  struct range rng;
};

struct request {
  http_method method;
  char path[MAXPATHLEN];
  char http_ver[3];
  struct request_headers headers;
};

struct response_file {
  int fd;
  size_t size;
  time_t last_modified;
  char path[MAXPATHLEN];
  ERRORS reason;
};

struct response_h {
  short status_code;
  size_t file_size;
  struct range content_range;
  const char *content_type;
  const bool should_keep_alive;
  time_t last_modified;
};

typedef struct {
  char port[6];
  char root[MAXPATHLEN];
} arguments;

struct dir_child {
  char name[256];
  bool is_dir;
};

#endif
