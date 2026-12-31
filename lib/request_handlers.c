#define _GNU_SOURCE
#include "defaults.c"
#include "encodings.c"
#include "helpers.c"
#include "response.c"
#include "utils.c"
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sendfile.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <time.h>

#ifndef _cafed_request_handlers
#define _cafed_request_handlers 1

struct handled_req {
  bool success;
  ERRORS reason;
  char remaining_reqs[MAXREQLEN];
  size_t next_req_size;
};

struct body_obj {
  char **body;
  bool is_chunked;
  ssize_t body_size;
  ssize_t size_increment;
  ssize_t already_read;
};

struct chunk_offset {
  ssize_t offset;
  size_t last_chunk_size_pos;
  ERRORS err;
};

struct chunk_offset are_chunks_complete(char *buf, ssize_t body_size,
                                        size_t start_from, char *parsed_body);
static ssize_t read_body(int socket, struct body_obj *body);

// Returns 0 when success.
// Doesn't mutate the original `req`
i8 parse_request(char *req, struct request *r, size_t limit) {
  memset(r, 0, sizeof(struct request));
  if (limit >= MAXREQLEN) {
    return REQ_HEADER_LONG;
  }
  char *reqptr, *subreqptr, req_copy[limit + 1];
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
    r->path[path_len - 1] = '\0'; // remove trailing /
  // version. idk what that means yet
  if (http_ver == NULL) {
    return -1;
  }
  i8 httpv_supported = is_supported_http_ver(http_ver);
  if (httpv_supported != 0)
    return httpv_supported;
  snprintf(r->http_ver, sizeof r->http_ver, "%s", http_ver);

  // Setting defaults
  r->headers.contentLength = -1;
  r->headers.rng.start = -1;
  r->headers.rng.end = -1;
  for (;;) {
    char *header = strtok_r(NULL, "\r\n", &reqptr);
    if (header == NULL)
      break;
    if (strlen(header) >= MAXREQHLEN) {
      // TODO: maybe write to warning/info log somewhere
      return REQ_HEADER_LONG;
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
      char *chunked_pos = strcasestr(subreqptr, "chunked");
      char *last_comma, *current_comma = subreqptr;
      do {
        ssize_t encoding_len = len_until(current_comma, ",", 1);
        encoding_len =
            encoding_len >= 0 ? encoding_len : (ssize_t)strlen(current_comma);
        if (!is_encoding_supported(current_comma, encoding_len))
          return REQ_UNSUPPORTED_ENCODE;

        last_comma = current_comma;
        // doesn't really matter in the first iteration
        current_comma += 1;
      } while ((current_comma = strstr(current_comma, ",")) != NULL);

      if (chunked_pos != NULL && last_comma - chunked_pos > 0) {
        return REQ_CHUNKED_LAST;
      }
      r->headers.is_chunked = chunked_pos != NULL;
    } else if (strcmp(name, "Content-Length") == 0) {
      r->headers.contentLength = to_size_t(subreqptr);
    } else if (strcmp(name, "Range") == 0 && r->method == HTTP_GET) {
      char *bytes_str = strtok_r(subreqptr, "=", &subreqptr);
      if (strncmp(bytes_str, "bytes", 5) != 0)
        continue;
      r->headers.rng = parse_range(subreqptr);
      // if (r->headers.rng.start == -1 && r->headers.rng.end == -1)
      //   return REQ_MALFORMED_RANGE;
      if (r->headers.rng.end == 0 && r->headers.rng.start != 0)
        return REQ_MALFORMED_RANGE;
      else if (r->headers.rng.end > 0 &&
               r->headers.rng.start > r->headers.rng.end) {
        r->headers.rng.start = -1;
        r->headers.rng.end = -1;
      }
    } else if (strcmp(name, "If-Modified-Since") == 0) {
      struct tm time_obj;
      // Handling all 3 expected date formats as per RFC 9110 5.6.7
      if (strptime(subreqptr, "%a, %d %b %Y %H:%M:%S GMT", &time_obj) != NULL)
        r->headers.if_modified_since = timegm(&time_obj);
      else if (strptime(subreqptr, "%a %b %d %H:%M:%S %Y", &time_obj) != NULL)
        r->headers.if_modified_since = timegm(&time_obj);
      else if (strptime(subreqptr, "%A, %d-%b-%y %H:%M:%S GMT", &time_obj) !=
               NULL)
        r->headers.if_modified_since = timegm(&time_obj);
    }
  }

  if (r->headers.contentLength > 0 && r->headers.is_chunked) {
    return REQ_CHUNKED_CONTLEN;
  }
  return 0;
}

struct handled_req handle_post_req(int socket, char *req_body, char **body,
                                   ssize_t expected_body_size,
                                   ssize_t already_read) {
  struct handled_req hreq = {
      .success = false, .reason = 0, .next_req_size = 0, .remaining_reqs = {0}};
  if (already_read + 1 > MAXBODYLEN) {
    hreq.reason = REQ_BODY_LARGE;
    return hreq;
  }

  // 1Mb
  bool is_chunked = expected_body_size < 0;
  size_t buff_size = !is_chunked ? expected_body_size + 1 : MAXREQLEN;
  char *buffered_body = malloc(buff_size);
  char *parsed_body = malloc(buff_size);
  memset(parsed_body, 0, buff_size);
  memcpy(buffered_body, req_body, already_read);
  memset(buffered_body + already_read, 0, buff_size - already_read);

  struct body_obj body_object = {.body = &buffered_body,
                                 .body_size = buff_size,
                                 .size_increment = MAXREQLEN,
                                 .is_chunked = is_chunked,
                                 .already_read = already_read};
  // buf = NULL so that i don't mutate the buf value unless i have the full body
  struct chunk_offset offset =
      are_chunks_complete(buffered_body, body_object.body_size, 0, NULL);

  if (offset.offset == 0) {
    // Directly in the `if` instead of storing in a var
    if (read_body(socket, &body_object) <= 0) {
      hreq.reason = REQ_BODY_LARGE;
      goto error;
    }
  } else if (offset.offset == -1) {
    // NIGGA WAAAT
    hreq.reason = offset.err;
    goto error;
  }

  if ((size_t)body_object.body_size > buff_size) {
    // TODO: maybe try to allocate only the space needed for the parsed
    // data without the chunk sizes and \r\n\r\n
    parsed_body = realloc(parsed_body, body_object.body_size);
    printf("reallocating parsed_body to %zd\n", body_object.body_size);
  }
  offset.offset = body_object.body_size - 1;
  offset.err = 0;
  if (is_chunked) {
    offset = are_chunks_complete(buffered_body, body_object.body_size, 0,
                                 parsed_body);
    if (offset.offset == -1) {
      hreq.reason = offset.err;
      goto error;
    }
  } else
    memcpy(parsed_body, buffered_body, body_object.body_size);

  hreq.success = offset.offset > 0;
  if (hreq.success) {
    hreq.next_req_size = strlen(*(body_object.body)) - offset.offset;
    memcpy(hreq.remaining_reqs, buffered_body + offset.offset,
           hreq.next_req_size);
    *body = parsed_body;
    goto success;
  }

error:
  free(parsed_body);
success:
  free(buffered_body);
  return hreq;
}

// Parses `*buf` and return `struct chunk_offset`.
// when the the chunks are complete, it returns the size of the chunked data
// (with the chunks meta data) and copies the parsed and cleaned data
// to `parsed_body` if it's not `NULL`
struct chunk_offset are_chunks_complete(char *buf, ssize_t body_size,
                                        size_t start_from, char *parsed_body) {
  size_t pos = start_from, parsed_pos = 0;
  ssize_t chunk_size;
  char *chunk_size_end; // pointer to \r\n (or ;) after the chunk_size

  struct chunk_offset ret = {
      .offset = -1,
      .last_chunk_size_pos = 0,
      .err = 0,
  };

  while (pos < (size_t)body_size) {
    ptrdiff_t ext_len = 0;
    char *ext = strstr(buf + pos, ";");
    chunk_size_end = strstr(buf + pos, "\r\n");
    if (ext != NULL) {
      // RFC 9112 7.1.1: anything after ';' on the size line must be ignored
      // Might do smthn with later tho
      ext_len += chunk_size_end - ext;
    }

    if (chunk_size_end == NULL)
      break;

    chunk_size = get_chunk_size(buf + pos);

    if (chunk_size == -1) {
      // SOMETHING WENT WRONG (CHUNK SIZE MALFORMED)
      ret.err = REQ_INVALID_CHUNK_SIZE;
      return ret;
    }
    if (chunk_size == 0) {
      // RFC 9112 7.1.2: header lines may follow the last chunk
      char *header_lines_end = strstr(chunk_size_end, "\r\n\r\n");
      ret.offset = header_lines_end != NULL ? (header_lines_end - buf) + 4 : 0;
      return ret;
    }

    ret.last_chunk_size_pos = pos;
    // Make sure the body size wouldn't exceed the limit
    if (parsed_pos + chunk_size > MAXBODYLEN) {
      ret.err = REQ_BODY_LARGE;
      return ret;
    }
    if (start_from == 0 && parsed_body != NULL) {
      memcpy(parsed_body + parsed_pos, chunk_size_end + 2, chunk_size);
    }
    parsed_pos += chunk_size;
    pos = (chunk_size_end - buf) + 2 + chunk_size + 2;
  }
  ret.offset = 0;
  return ret;
}

// `body` should be malloc'd and free'd by the caller.
// For now all the body is kept in memory.
// Consider putting the buffered data in a tmp file
static ssize_t read_body(int socket, struct body_obj *body) {
  if (body->body_size >= MAXBODYLEN - 1)
    return -1;

  struct chunk_offset co =
      are_chunks_complete(*(body->body), body->body_size, 0, NULL);
  // +1 for the \0
  ssize_t total_read = body->already_read + 1;
  while (total_read <= body->body_size &&
         (!body->is_chunked || co.offset == 0)) {
    if (body->body_size >= MAXBODYLEN - 1)
      return -1;
    if (total_read == body->body_size) {
      if (!body->is_chunked) {
        break;
      }
      *(body->body) = realloc(*(body->body), total_read + body->size_increment);
      body->body_size = total_read + body->size_increment;
    }
    ssize_t recvd = recv(socket, *(body->body) + total_read - 1,
                         body->body_size - total_read, 0);
    if (recvd < 0) {
      perror("read_body");
      return -1;
    } else if (recvd == 0) {
      if (total_read == 0) {
        return -1;
      } else {
        break;
      }
    }
    co = are_chunks_complete(*(body->body), body->body_size,
                             co.last_chunk_size_pos, NULL);
    if (co.offset == -1)
      return -1;

    total_read += recvd;
  }

  return total_read;
}

static bool been_updated_since(time_t last_modified, time_t check_time) {
  return check_time == 0 ? true : last_modified > check_time;
}

ssize_t send_response(int socket, struct request req, struct response_h *res,
                      struct response_file file) {
  char head[RESHEADLEN];
  size_t to_send = file.size, calculated_start = 0;
  bool is_changed = false,
       is_dir = file.fd == -1 && file.reason == REQ_PATH_DIR;
  ssize_t sent = 0;
  if (file.fd == -1) {
    switch (file.reason) {
    case REQ_PATH_DIR: // will be handled bellow
      break;
    default:
      fprintf(stdout, "Couldn't load the file: %s\n", req.path);
      res->status_code = 404;
      break;
    }
  } else if ((req.method == HTTP_GET || req.method == HTTP_HEAD) &&
             !been_updated_since(file.last_modified,
                                 req.headers.if_modified_since)) {
    res->status_code = 304;
  }
  if (file.size != 0) {
    if (req.headers.rng.end != -1) {
      calculated_start = req.headers.rng.start != -1
                             ? (size_t)req.headers.rng.start
                         : (size_t)req.headers.rng.end < file.size
                             ? file.size - req.headers.rng.end
                             : 0;

      if (calculated_start < file.size) {
        sent = calculated_start;
        to_send = MIN(req.headers.rng.end - calculated_start + 1,
                      file.size - calculated_start);
        is_changed = true;
      } else {
        res->status_code = 416;
        char extra_headers[255];
        snprintf(extra_headers, 255, "Content-Range: bytes */%zu", file.size);
        printf("%zd\n", send_error(socket, 416, extra_headers,
                                   "Start exceeds the requested file's size."));
        return -1;
      }
    } else if (req.headers.rng.start > 0) {
      if (req.headers.rng.start >= (ssize_t)file.size) {
        res->status_code = 416;
        char extra_headers[255];
        snprintf(extra_headers, 255, "Content-Range: bytes */%zu\r\n",
                 file.size);
        printf("%zd\n", send_error(socket, 416, extra_headers,
                                   "Start exceeds the requested file's size."));
        return -1;
      }
      calculated_start = req.headers.rng.start;
      to_send -= req.headers.rng.start;
      is_changed = true;
    }

    if (is_changed) {
      res->content_range.start = calculated_start;
      res->content_range.end = calculated_start + to_send - 1;
      res->status_code = 206;
    }
  }

  size_t head_len;
  if (is_dir) {
    char *html = NULL;
    ssize_t total = build_dir_index(file.path, &html);
    if (total == -1) {
      res->status_code = 400;
      res->file_size =
          send_error(socket, 400, NULL, "Smthn went wrong my dude.");
      // free(html);
      return res->file_size;
    }

    res->content_type = "text/html; charset=utf-8";
    res->file_size = (size_t)total;
    head_len = build_response_head(head, sizeof head, *res);
    send(socket, head, head_len, 0);
    send(socket, html, total, 0);
    free(html);
  } else {
    head_len = build_response_head(head, sizeof head, *res);
    send(socket, head, head_len, 0);
    sent = calculated_start;

    if ((req.method != HTTP_HEAD && res->status_code >= 200 &&
         res->status_code <= 299) ||
        is_dir) {
      while (to_send > 0) {

        ssize_t n = sendfile(socket, file.fd, &sent, MIN(to_send, MAXRESLEN));
        if (n == -1) {
          if (errno == EINTR)
            continue; // interrupted by a signal, retry
          perror("sendfile");
          break;
        }
        if (n == 0)
          break;

        to_send -= n;
        sent += n;
      }
    }
  }
  return sent + (ssize_t)head_len;
}

#endif
