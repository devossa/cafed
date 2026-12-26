#include <asm-generic/errno.h>
#define _GNU_SOURCE
// #define _POSIX_C_SOURCE 200809L

#include "lib/defaults.c"
#include "lib/helpers.c"
#include "lib/logging.c"
#include "lib/request_handlers.c"
#include "lib/response.c"
#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sendfile.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

void conf_sock_opt(int socket);
static long elapsed_msec(struct timespec start, struct timespec end);
int child_handle_req(int socket, struct sockaddr_storage *incoming,
                     arguments *args);

bool pipe_broken = false;
static void sigpipe_handler(int signum) {
  /* Take appropriate actions for signal delivery */
  printf("Handling SIGPIPE: %d\n", signum);
  pipe_broken = true;
}

int main(int argc, char **argv) {
  struct sigaction sa;
  sa.sa_handler = sigpipe_handler;
  sigemptyset(&sa.sa_mask);
  if (sigaction(SIGPIPE, &sa, NULL) == -1) {
    fprintf(stderr, "Couldn't initiate SIGPIPE handler.");
  }
  struct sigaction sc;
  sc.sa_handler = SIG_IGN;
  sigemptyset(&sc.sa_mask);
  if (sigaction(SIGCHLD, &sc, NULL) == -1) {
    fprintf(stderr, "Couldn't initiate SIGCHLD handler.");
  }

  arguments args;
  if (handle_args(argc, argv, &args) == -1) {
    exit(1);
  }
  printf("%s %s\n", args.root, args.port);

  if (init_logs() == -1) {
    fprintf(stderr, "Couldn't initialize log files.");
    perror("log:");
    return 1;
  }

  struct addrinfo info;
  memset(&info, 0, sizeof info);  // make sure the struct is empty
  info.ai_family = AF_UNSPEC;     // don't care IPv4 or IPv6
  info.ai_socktype = SOCK_STREAM; // TCP stream sockets
  info.ai_flags = AI_PASSIVE;     // fill in my IP for me

  char hostname[INET_ADDRSTRLEN];
  gethostname(hostname, INET_ADDRSTRLEN);
  // printf("%s\n", hostname);
  int status;
  struct addrinfo *servinfo; // will point to the results
  if ((status = getaddrinfo(NULL, args.port, &info, &servinfo)) != 0) {
    fprintf(stderr, "ERROR: %s\n", gai_strerror(status));
    exit(1);
  }

  int sfd =
      socket(servinfo->ai_family, servinfo->ai_socktype, servinfo->ai_protocol);
  conf_sock_opt(sfd);
  int b = bind(sfd, servinfo->ai_addr, servinfo->ai_addrlen);
  if (b == -1) {
    fprintf(stderr, "Couldn't bind to port %s\n", args.port);
    perror("bind");
    exit(1);
  }
  // int c = connect(s, servinfo->ai_addr, servinfo->ai_addrlen);

  int l = listen(sfd, BACKLOG);
  if (l == -1) {
    fprintf(stderr, "Couldn't start listening\n");
    perror("listen");
    exit(1);
  }

  char ipaddress[INET_ADDRSTRLEN];
  struct sockaddr_in *ipv4 = (struct sockaddr_in *)servinfo->ai_addr;
  inet_ntop(AF_INET, &(ipv4->sin_addr), ipaddress, INET_ADDRSTRLEN);
  printf("started listening on: %s:%s\n", ipaddress, args.port);
  freeaddrinfo(servinfo); // not used anymore

  for (;;) {
    struct sockaddr_storage incoming;
    socklen_t inc_size = sizeof(incoming);
    int client_socket = accept(sfd, (struct sockaddr *)&incoming, &inc_size);
    pid_t new_pid = fork();
    if (new_pid == -1) {
      perror("fork");
    } else if (new_pid != 0) {
      close(client_socket);
      continue;
    }

    close(sfd);
    child_handle_req(client_socket, &incoming, &args);
    break;
  }

  close_logs();
  close(sfd);

  return 0;
}

int child_handle_req(int socket, struct sockaddr_storage *incoming,
                     arguments *args) {
  struct timeval tv = {
      .tv_sec = REQTIMEOUT,
      .tv_usec = 0,
  };
  setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
  char their_ip[INET6_ADDRSTRLEN];
  inet_ntop(incoming->ss_family, get_in_addr((struct sockaddr *)incoming),
            their_ip, INET6_ADDRSTRLEN);
  printf("Incoming connection from: %s\n", their_ip);

  struct timespec start, end;
  if (clock_gettime(CLOCK_MONOTONIC, &start) != 0) {
    perror("clock_gettime");
    goto clean_child;
  }

  struct response_file file;
  memset(&file, 0, sizeof(struct response_file));
  int num_req = 0;
  char req[MAXREQLEN + 1], req_headers[MAXREQLEN + 1];
  char *body = NULL;
  memset(req, 0, MAXREQLEN + 1);
  size_t total_read = 0, start_of_body = 0;

  for (;;) {
    if (pipe_broken) {
      exit(1);
    }
    ssize_t recvd;
    struct request r = {0};
    i8 headers_parsed = 0;
    bool body_recvd = false, req_cleared = false;
    ssize_t body_size = 0;
    // this is not good
    // if i get half the second request with the first one
    // i get stuck in an infinite loop
    // needs a better condition
    while (true) {
      if (headers_parsed || body_recvd) {
        printf("BODY RECEIVED... BREAKING %d %d\n", headers_parsed, body_recvd);
        break;
      }
      ssize_t h_len = len_until(req, "\r\n\r\n", 4);
      if ((h_len == -1 && strlen(req) >= MAXREQLEN) || h_len >= MAXREQLEN) {
        send_error(socket, 431, NULL, "Unable to parse request");
        goto clean_child;
      }

      if (total_read != 0) {
        start_of_body = headers_complete(req, total_read);
        if (start_of_body > 0) {
          num_req++;
          headers_parsed = parse_request(req, &r, start_of_body);

          if (headers_parsed != 0) {
            switch (headers_parsed) {
            case REQ_URI_LONG:
              send_error(socket, 414, NULL, "URI Too Long");
              break;
            case REQ_UNSUPPORTED_HTTPV:
              send_error(socket, 505, NULL, "Unsupported HTTP version");
              break;
            case REQ_HEADER_LONG:
              send_error(socket, 431, NULL, "Content too large");
              break;
            case REQ_CHUNKED_LAST:
              send_error(
                  socket, 400, NULL,
                  "Chunked must be the final transfer coding (RFC 9112 6.3)");
              break;
            case REQ_CHUNKED_CONTLEN:
              send_error(
                  socket, 400, NULL,
                  "Chunked requests can't have a Content-Length as well");
              break;
            case REQ_UNSUPPORTED_ENCODE:
              send_error(socket, 501, NULL, "Unsupported encoding type");
              break;
            case REQ_MALFORMED_RANGE:
              send_error(socket, 416, NULL, "Malformed Range");
              break;
              // Will add more
            default:
              send_error(socket, 400, NULL, "Unable to parse request");
            }
            goto clean_child;
          }

          if (r.method == HTTP_POST &&
              ((r.headers.contentLength == -1 && r.headers.is_chunked) ||
               r.headers.contentLength > body_size)) {
            ssize_t already_read = strlen(req) - start_of_body;
            struct handled_req handled =
                handle_post_req(socket, req + start_of_body, &body,
                                r.headers.contentLength, already_read);
            if (handled.success) {
              // because i need it later for logs (i'm using strtok :sigh:)
              memcpy(req_headers, req, MAXREQLEN);
              memcpy(req, handled.remaining_reqs, handled.next_req_size);
              memset(req + handled.next_req_size, 0,
                     MAXREQLEN - handled.next_req_size);
              total_read = handled.next_req_size;
              body_recvd = true;
              req_cleared = true;
            } else {
              if (handled.reason == REQ_UNVALID_CHUNK_SIZE) {
                send_error(socket, 400, NULL, "Unvalid chunk size");
              } else if (handled.reason == REQ_BODY_LARGE) {
                send_error(socket, 413, NULL, "Body size too big");
              } else {
                send_error(socket, 400, NULL, "Unable to read body");
              }
              goto clean_child;
            }
          }

          break;
        }
      }
      recvd = recv(socket, req + total_read, MAXREQLEN - total_read, 0);

      if (recvd < 0) {
        if (errno == EWOULDBLOCK) { // don't care if connection: keep-alive
          goto clean_child;
        }
        goto clean_child;
      } else if (recvd == 0) {
        if (total_read == 0) {
          goto clean_child;
        } else {
          break;
        }
      }
      total_read += recvd;
    }
    if (total_read >= sizeof(req)) {
      fprintf(stderr, "Request headers too big\n");
      send_error(socket, 431, NULL, "Request headers too big");
      goto clean_child;
    }
    // ###################### END OF READING PHASE #############################
    putchar('\n');
    char full_path[MAXPATHLEN * 2]; // not the best solution imo
    snprintf(full_path, sizeof(full_path), "%s%s", args->root, r.path);
    file = getFileFromPath(full_path);
    struct response_h res = {.file_size = file.size,
                             .status_code = 200,
                             .content_type = (char *)get_mime(file.path),
                             .should_keep_alive =
                                 r.headers.connection != CLOSE_CONNECTION,
                             .last_modified = file.last_modified};

    if (file.fd == -1) {
      fprintf(stdout, "Couldn't load the file: %s\n", r.path);
      res.status_code = 404;
    } else if ((r.method == HTTP_GET || r.method == HTTP_HEAD) &&
               !been_updated_since(file.last_modified,
                                   r.headers.if_modified_since)) {
      res.status_code = 304;
    }
    ssize_t total_sent = send_response(socket, r, &res, file);
    // Remove already handled request and continue on with the next one
    // (if there's one)
    if (!req_cleared) {
      memcpy(req_headers, req, MAXREQLEN);
      memmove(req, req + start_of_body, MAXREQLEN - start_of_body);
      total_read -= start_of_body;
      memset(req + total_read, 0, MAXREQLEN - total_read);
    }

    char logstr[MAXREQLEN];
    if (clock_gettime(CLOCK_MONOTONIC, &end) != 0) {
      perror("clock_gettime");
      goto clean_child;
    }
    struct log_data_t log_data = {
        .ip = their_ip,
        .code = res.status_code,
        // strtok mutates the flippin first arg. annoying little func
        .req_header = strtok(req_headers, "\r"),
        .bytes_sent = total_sent,
        .duration = elapsed_msec(start, end),
    };
    generate_log(logstr, MAXREQLEN, &log_data);
    if (write_log(logstr, LOG_ACCESS) == -1) {
      fprintf(stderr, "Error writing to log");
    }
    if (!res.should_keep_alive)
      goto clean_child;
    free(body);
    body = NULL;
  }

clean_child:
  free(body);
  body = NULL;

  close(file.fd);
  close(socket);

  printf("#######%d reqs#########\n"
         "#######CLOSING#########\n",
         num_req);
  exit(0);
}

void conf_sock_opt(int socket) {
  int yes = 1;

  setsockopt(socket, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
}

static long elapsed_msec(struct timespec start, struct timespec end) {
  return ((double)(end.tv_sec - start.tv_sec) * 1000 +
          (double)(end.tv_nsec - start.tv_nsec) / 1e6);
}
