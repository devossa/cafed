#include "defaults.c"
#include "helpers.c"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>

#ifndef _cafed_request_handlers
#define _cafed_request_handlers 1

struct handled_req {
  bool success;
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

size_t are_chunks_complete(char *buf, ssize_t body_size, char *parsed_body);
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

  // Setting defaults
  r->headers.contentLength = -1;
  for (;;) {
    char *header = strtok_r(NULL, "\r\n", &reqptr);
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

    // if (strcmp(path, "/") == 0)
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
      r->headers.is_chunked = strstr(subreqptr, "chunked") != NULL;
    } else if (strcmp(name, "Content-Length") == 0) {
      r->headers.contentLength = to_size_t(subreqptr);
    }
  }
  return 0;
}

struct handled_req handle_post_req(int socket, char *req_body, char **body,
                                   ssize_t expected_body_size,
                                   ssize_t already_read) {
  struct handled_req hreq = {
      .success = false, .next_req_size = 0, .remaining_reqs = {0}};
  if (already_read + 1 > MAXBODYLEN)
    return hreq;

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
  if (!are_chunks_complete(buffered_body, body_object.body_size, NULL)) {
    // Directly in the `if` instead of storing in a var
    if (read_body(socket, &body_object) <= 0) {
      free(buffered_body);
      free(parsed_body);
      return hreq;
    }
  }

  if ((size_t)body_object.body_size > buff_size) {
    // TODO: maybe try to allocate only the space needed for the parsed
    // data without the chunk sizes and \r\n\r\n
    parsed_body = realloc(parsed_body, body_object.body_size);
  }
  size_t offset = body_object.body_size - 1;
  if (is_chunked)
    offset =
        are_chunks_complete(buffered_body, body_object.body_size, parsed_body);
  else
    memcpy(parsed_body, buffered_body, body_object.body_size);
  hreq.success = offset > 0;
  hreq.next_req_size = strlen(*(body_object.body)) - offset;
  memcpy(hreq.remaining_reqs, buffered_body + offset, hreq.next_req_size);
  free(buffered_body);
  *body = parsed_body;
  return hreq;
}

size_t are_chunks_complete(char *buf, ssize_t body_size, char *parsed_body) {
  size_t pos = 0, parsed_pos = 0;
  ssize_t chunk_size;
  char *chunk_size_end; // pointer to \r\n after the chunk_size

  while (pos < (size_t)body_size &&
         (chunk_size_end = strstr(buf + pos, "\r\n")) != NULL) {
    chunk_size = strtohex(buf + pos);
    if (chunk_size == -1) {
      // SOMETHING WENT WRONG (CHUNK SIZE MALFORMED)
      break;
    }
    if (chunk_size == 0) {
      return strncmp(chunk_size_end, "\r\n\r\n", 4) == 0
                 ? (chunk_size_end - buf) + 4
                 : 0;
    }
    parsed_pos += chunk_size;
    if (parsed_body != NULL) {
      memcpy(parsed_body + parsed_pos, chunk_size_end + 2, chunk_size);
    }

    pos = (chunk_size_end - buf) + 2 + chunk_size + 2;
  }
  return 0;
}

// `body` should be malloc'd and free'd by the caller.
// For now all the body is kept in memory.
// Consider putting the buffered data in a tmp file
static ssize_t read_body(int socket, struct body_obj *body) {
  if (body->body_size >= MAXBODYLEN - 1)
    return -1;

  // +1 for the \0
  ssize_t total_read = body->already_read + 1;
  while (total_read <= body->body_size &&
         (!body->is_chunked ||
          !are_chunks_complete(*(body->body), body->body_size, NULL))) {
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
    total_read += recvd;
  }

  return total_read;
}

#endif
