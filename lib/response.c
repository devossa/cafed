#include "defaults.c"
#include "helpers.c"
#include <string.h>

#ifndef _cafed_response
#define _cafed_response 1;


ssize_t send_error(int socket_fd, short errCode, const char *errMsg) {
  char head[RESHEADLEN];
  struct response_h res = {.body_size = strlen(errMsg),
                           .status_code = errCode,
                           .content_type = "text/html"};
  int head_len = build_response_head(head, sizeof head, res);
  char full_response[head_len + strlen(errMsg) + 2];
  strcpy(full_response, head);
  strcpy(full_response + head_len, errMsg);
  strcpy(full_response + head_len + strlen(errMsg), "\n");
  return send(socket_fd, full_response, head_len + strlen(errMsg) + 2, 0);
}

#endif
