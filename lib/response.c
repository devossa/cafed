#include "defaults.c"
#include "helpers.c"
#include <string.h>

#ifndef _cafed_response
#define _cafed_response 1;

ssize_t send_error(int socket_fd, short errCode, const char *extra_headers,
                   const char *errMsg) {
  char head[RESHEADLEN];
  int extra_headers_len = extra_headers != NULL ? strlen(extra_headers) : 0;
  struct response_h res = {.file_size = strlen(errMsg),
                           .status_code = errCode,
                           .content_type = "text/html"};
  int head_len = build_response_head(head, sizeof head, res);
  char full_response[head_len + extra_headers_len + strlen(errMsg) + 1];
  strcpy(full_response, head);
  if (extra_headers_len != 0) {
    strcpy(full_response + head_len - 2, extra_headers);
    strcpy(full_response + head_len + extra_headers_len - 4, "\r\n\r\n");
  }
  strcpy(full_response + head_len + extra_headers_len, errMsg);
  return send(socket_fd, full_response,
              head_len + strlen(errMsg) + extra_headers_len, 0);
}

#endif
