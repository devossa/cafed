#define _GNU_SOURCE
// #define _POSIX_C_SOURCE 200809L

#include "helpers.c"
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/sendfile.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#define PORT "6969"
#define BACKLOG 2
#define MAXREQLEN 16 * 1024

// get sockaddr, IPv4 or IPv6:
void *get_in_addr(struct sockaddr *sa) {
  if (sa->sa_family == AF_INET) {
    return &(((struct sockaddr_in *)sa)->sin_addr);
  }
  return &(((struct sockaddr_in6 *)sa)->sin6_addr);
}

static int headers_complete(const char *buf, size_t len) {
  for (size_t i = 0; i + 3 < len; i++)
    if (memcmp(buf + i, "\r\n\r\n", 4) == 0)
      return 1;
  return 0;
}

int main(void) {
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
  if ((status = getaddrinfo(NULL, PORT, &info, &servinfo)) != 0) {
    fprintf(stderr, "ERROR: %s\n", gai_strerror(status));
    exit(1);
  }

  // while ((curr = servinfo->ai_next) != NULL) {
  //   struct sockaddr_in *ipv4 = (struct sockaddr_in *)curr->ai_addr;
  //   char ipaddress[INET_ADDRSTRLEN];
  //   inet_ntop(AF_INET, &(ipv4->sin_addr), ipaddress, INET_ADDRSTRLEN);
  //   printf("%s\n", ipaddress);
  // }

  //
  int sfd =
      socket(servinfo->ai_family, servinfo->ai_socktype, servinfo->ai_protocol);
  int yes = 1;
  setsockopt(sfd, SOL_SOCKET, SO_REUSEPORT, &yes, sizeof yes);
  int b = bind(sfd, servinfo->ai_addr, servinfo->ai_addrlen);
  if (b == -1) {
    fprintf(stderr, "Couldn't bind to port %s\n", PORT);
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
  printf("started listening on: %s:%s\n", ipaddress, PORT);
  freeaddrinfo(servinfo); // not used anymore

  for (;;) {
    struct sockaddr_storage incoming;
    socklen_t inc_size = sizeof(incoming);
    int client_socket = accept(sfd, (struct sockaddr *)&incoming, &inc_size);
    char their_ip[INET6_ADDRSTRLEN];
    inet_ntop(incoming.ss_family, get_in_addr((struct sockaddr *)&incoming),
              their_ip, INET6_ADDRSTRLEN);
    printf("Incoming connection from: %s\n", their_ip);

    char req[MAXREQLEN];
    int recvd;
    size_t i = 0;
    while (i * 10 < sizeof(req)) {
      recvd = recv(client_socket, req + i, 10, 0);
      if (recvd <= 0) {
        break;
      }
      i += (size_t)recvd;
      if (headers_complete(req, i))
        break;
    }

    int index_html = open("index.html", O_RDONLY);
    if (index_html == -1) {
      fprintf(stdout, "Couldn't load the html file\n");
      exit(1);
    }

    char head[128];
    struct stat index_stat;
    fstat(index_html, &index_stat);
    int head_len = build_response_head(head, sizeof head, index_stat.st_size);

    printf("REQUEST SIZE: %lu\n", strlen(req));
    // fwrite(req, 1, strlen(req), stdout);
    // struct request r;
    // memset(&r, 0, sizeof r);
    // parse_request(req, &r);
    putchar('\n');
    send(client_socket, head, (size_t)head_len, 0);
    // send(client_socket, html, strlen(html), 0);
    sendfile(client_socket, index_html, NULL, MAXREQLEN);
    close(client_socket);

    // printf("Client disconnected\n");
    printf("########################\n");
    close(index_html);
    // printf("\n");
  }
  close(sfd);
  return 0;
}
