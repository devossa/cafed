#include <errno.h>
#define _GNU_SOURCE
// #define _POSIX_C_SOURCE 200809L

#include "lib/defaults.c"
#include "lib/helpers.c"
#include "lib/response.c"
#include <arpa/inet.h>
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

int pipe_broken = 0;
static void handler(int signum) {
  /* Take appropriate actions for signal delivery */
  printf("Handling SIGPIPE: %d\n", signum);
}

int main(int argc, char **argv) {
  struct sigaction sa;
  sa.sa_handler = handler;
  sigemptyset(&sa.sa_mask);
  if (sigaction(SIGPIPE, &sa, NULL) == -1) {
    fprintf(stderr, "Couldn't initiate signal handler.");
  }

  arguments args;
  if (handle_args(argc, argv, &args) == -1) {
    exit(1);
  }
  printf("%s %s\n", args.root, args.port);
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
    struct timeval tv = {
        .tv_sec = REQTIMEOUT,
        .tv_usec = 0,
    };
    setsockopt(client_socket, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    char their_ip[INET6_ADDRSTRLEN];
    inet_ntop(incoming.ss_family, get_in_addr((struct sockaddr *)&incoming),
              their_ip, INET6_ADDRSTRLEN);
    printf("Incoming connection from: %s\n", their_ip);

    char req[MAXREQLEN];
    ssize_t recvd;
    size_t i = 0;
    while (i < sizeof(req)) {
      recvd = recv(client_socket, req + i, 10,
                   0); // TODO: inverstigate potential overflow
      if (recvd <= 0) {
        printf("recv: %zu\n", recvd);
        goto closeConnection;
      }
      i += recvd;
      if (are_headers_complete(req, i))
        break;
    }
    if (i >= sizeof(req)) {
      fprintf(stderr, "Request headers too big\n");
      send_error(client_socket, 413, "Request headers too big");
      goto closeConnection;
    }

    printf("REQUEST SIZE: %lu\n", strlen(req));
    printf("%s\n", req);
    struct request r;
    memset(&r, 0, sizeof r);
    int parsed = parse_request(req, &r);
    if (parsed != 0) {
      switch (parsed) {
      case REQ_URI_LONG:
        send_error(client_socket, 414, "URI Too Long");
      } // Will add more
      goto closeConnection;
    }
    putchar('\n');
    char full_path[MAXPATHLEN * 2]; // not the best solution imo
    snprintf(full_path, sizeof(full_path), "%s%s", args.root, r.path);
    struct response_file file = getFileFromPath(full_path);

    struct response_h res = {.body_size = file.size,
                             .status_code = 200,
                             .content_type = (char *)get_mime(file.path)};
    char head[RESHEADLEN];
    if (file.fd == -1) {
      fprintf(stdout, "Couldn't load the file: %s\n", r.path);
      res.status_code = 404;
      // exit(1);
    }
    int head_len = build_response_head(head, sizeof head, res);
    send(client_socket, head, (size_t)head_len, 0);
    if (res.status_code == 200) {
      off_t sent = 0;

      while (sent < file.size) {
        ssize_t n = sendfile(client_socket, file.fd, &sent, MAXRESLEN);
        if (n == -1) {
          if (errno == EINTR)
            continue;         // interrupted by a signal, retry
          perror("sendfile");
          break;
        }
        if (n == 0)
          break;
      }
    }
    close(file.fd);
    printf("########################\n");

  closeConnection:
    close(client_socket);
  }
  close(sfd);
  return 0;
}

void conf_sock_opt(int socket) {
  int yes = 1;

  setsockopt(socket, SOL_SOCKET, SO_REUSEPORT, &yes, sizeof yes);
}
