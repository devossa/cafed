#include <stddef.h>
#include <stdio.h>
#include <string.h>

struct request {
  char method[7];
  char path[255];
  char http_ver[3];
};

// struct response_h {
//   short statusCode;
// };

void parse_request(char *req, struct request *r) {
  // struct request requestHeader;
  // memcpy(requestHeader.method, req, );
  char *method = strtok(req, " ");
  char *path = strtok(NULL, " ");
  char *http_ver = strtok(NULL, "\r\n");
  snprintf(r->method, sizeof r->method, "%s", method);
  snprintf(r->path, sizeof r->path, "%s", path);
  snprintf(r->http_ver, sizeof r->http_ver, "%s", http_ver);
}

int build_response_head(char *head, size_t maxlen, size_t body_size) {
  return snprintf(head, maxlen,
                  "HTTP/1.1 200 OK\r\n"
                  "Content-Type: text/html\r\n"
                  "Content-Length: %zu\r\n"
                  "Connection: close\r\n"
                  "\r\n",
                  body_size);
}
