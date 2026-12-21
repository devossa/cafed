#include <asm-generic/errno.h>
#define _GNU_SOURCE
// #define _POSIX_C_SOURCE 200809L

#include "lib/defaults.c"
#include "lib/helpers.c"
#include "lib/logging.c"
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

// `body` should be malloc'd and free'd by the caller.
// For now all the body is kept in memory.
// Consider putting the buffered data in a tmp file
ssize_t read_body(int socket, char *body, ssize_t body_size,
                  ssize_t already_read) {
  if (body_size >= MAXBODYLEN - 1)
    return -1;

  printf("allocated %zu\n"
         "already read %zu\n",
         body_size, already_read);
  ssize_t total_read = already_read;

  while (total_read + 1 < body_size) {
    ssize_t recvd = recv(socket, body + total_read, body_size - total_read, 0);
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
  printf("total: %zu\n", total_read);
  printf("body: [%s]\n", body);

  return total_read;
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
  char req[MAXREQLEN];
  char *body = malloc(1);
  memset(req, 0, MAXREQLEN);
  size_t total_read = 0, start_of_body = 0;

  for (;;) {
    if (pipe_broken) {
      exit(1);
    }
    ssize_t recvd;
    struct request r;
    i8 headers_parsed = 0;
    bool body_recvd = false;
    ssize_t body_size = 0;
    // this is not good
    // if i get half the second request with the first one
    // i get stuck in an infinite loop
    // needs a better condition
    while (true) {
      if (headers_parsed || body_recvd)
        break;

      if (headers_parsed) {
        if (r.method == HTTP_POST && r.headers.contentLength > body_size) {
          body = realloc(body, r.headers.contentLength + 1);
          ssize_t already_read = strlen(req) - start_of_body;
          memcpy(body, req + start_of_body, already_read);
          memset(body + already_read, 0,
                 r.headers.contentLength - already_read + 1);
          body_size += read_body(socket, body, r.headers.contentLength + 1,
                                 already_read);
          if (body_size == r.headers.contentLength)
            body_recvd = true;
          continue;
        }
      } else {
        start_of_body = headers_complete(req, total_read);
        if (start_of_body > 0) {
          num_req++;
          headers_parsed = true;
          headers_parsed = parse_request(req, &r, start_of_body);
          if (headers_parsed != 0) {
            switch (headers_parsed) {
            case REQ_URI_LONG:
              send_error(socket, 414, "URI Too Long");
              break;
            case REQ_UNSUPPORTED_HTTPV:
              send_error(socket, 505, "Unsupported HTTP version");
              break;
            case REQ_HEADER_LONG:
              send_error(socket, 431, "Content too large");
              break;
              // Will add more
            default:
              send_error(socket, 400, "Unable to parse request");
            }
            goto clean_child;
          } else {
            printf("r->headers.connection: %d\n", r.headers.connection);
            if (r.method == HTTP_POST && r.headers.contentLength > body_size) {
              body = realloc(body, r.headers.contentLength + 1);
              ssize_t already_read = strlen(req) - start_of_body;
              memcpy(body, req + start_of_body, already_read);
              memset(body + already_read, 0,
                     r.headers.contentLength - already_read + 1);
              body_size += read_body(socket, body, r.headers.contentLength + 1,
                                     already_read);
              if (body_size == r.headers.contentLength)
                body_recvd = true;
              free(body);
            }
          }
          break;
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
    }
    if (total_read >= sizeof(req)) {
      fprintf(stderr, "Request headers too big\n");
      send_error(socket, 431, "Request headers too big");
      goto clean_child;
    }
    // ###################### END OF READING PHASE #############################

    putchar('\n');
    char full_path[MAXPATHLEN * 2]; // not the best solution imo
    snprintf(full_path, sizeof(full_path), "%s%s", args->root, r.path);
    file = getFileFromPath(full_path);
    struct response_h res = {.body_size = file.size,
                             .status_code = 200,
                             .content_type = (char *)get_mime(file.path),
                             .should_keep_alive =
                                 r.headers.connection != CLOSE_CONNECTION};

    if (file.fd == -1) {
      fprintf(stdout, "Couldn't load the file: %s\n", r.path);
      res.status_code = 404;
    }
    char head[RESHEADLEN];
    int head_len = build_response_head(head, sizeof head, res);
    send(socket, head, (size_t)head_len, 0);
    off_t sent = 0;
    if (r.method != HTTP_HEAD && res.status_code == 200) {
      while ((size_t)sent < file.size) {
        ssize_t n = sendfile(socket, file.fd, &sent, MAXRESLEN);
        if (n == -1) {
          if (errno == EINTR)
            continue; // interrupted by a signal, retry
          perror("sendfile");
          break;
        }
        if (n == 0)
          break;
      }
    }
    // Remove already handled request and continue on with the next one
    // (if there's one)
    memmove(req, req + start_of_body, MAXREQLEN - start_of_body);
    total_read -= start_of_body;
    memset(req + total_read, 0, MAXREQLEN - total_read);
    // if (total_read != 0) {
    //   read_more = true;
    // }

    char logstr[MAXREQLEN];
    if (clock_gettime(CLOCK_MONOTONIC, &end) != 0) {
      perror("clock_gettime");
      goto clean_child;
    }
    struct log_data_t log_data = {
        .ip = their_ip,
        .code = res.status_code,
        .req_header = strtok(req, "\n"),
        .bytes_sent = sent + head_len,
        .duration = elapsed_msec(start, end),
    };
    generate_log(logstr, MAXREQLEN, &log_data);
    if (write_log(logstr, LOG_ACCESS) == -1) {
      fprintf(stderr, "Error writing to log");
    }
    if (!res.should_keep_alive)
      goto clean_child;
  }

clean_child:
  free(body);

  close(file.fd);
  close(socket);

  // printf("#######%d reqs#########\n"
  //        "#######CLOSING#########\n"
  //        "/\\/\\/\\/\\/\\/\\/\\/\\/\\/\\/\\/\n",
  //        num_req);
  exit(0);
}

void conf_sock_opt(int socket) {
  int yes = 1;

  setsockopt(socket, SOL_SOCKET, SO_REUSEPORT, &yes, sizeof yes);
}

static long elapsed_msec(struct timespec start, struct timespec end) {
  return ((double)(end.tv_sec - start.tv_sec) * 1000 +
          (double)(end.tv_nsec - start.tv_nsec) / 1e6);
}
