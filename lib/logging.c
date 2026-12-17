#include "defaults.c"
#include <fcntl.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifndef _cafed_logging
#define _cafed_logging 1

static int access_file = -1, error_file = -1;

typedef enum {
  LOG_ACCESS,
  LOG_ERROR,
} LOG_LEVELS;

struct log_data_t {
  char *ip;
  char *req_header;
  short code;
  size_t bytes_sent;
  long duration;
};

int init_logs() {
  access_file =
      open(LOGSROOT "/access.log", O_WRONLY | O_APPEND | O_CREAT, 0640);
  error_file = open(LOGSROOT "/error.log", O_WRONLY | O_APPEND | O_CREAT, 0640);
  if (access_file == -1 || error_file == -1)
    return -1;

  return 0;
}

int write_log(char *str, LOG_LEVELS level) {
  if (access_file == -1 || error_file == -1) {
    fprintf(stderr, "Please make sure the logs are initialized.");
    return -1;
  }
  switch (level) {
  case LOG_ACCESS:
    return write(access_file, str, strlen(str));
  case LOG_ERROR:
    return write(error_file, str, strlen(str));
  }
  return 0;
}

void close_logs() {
  close(access_file);
  close(error_file);
}

// Final result should be in this format
// 127.0.0.1 - - [16/Dec/2026:09:37:12 +0100] "GET /index.html HTTP/1.1" 200
// 5120 "-" "curl/8.5.0" 75
void generate_log(char *restrict buf, size_t maxlen,
                  struct log_data_t *log_data) {
  time_t t = time(NULL);
  struct tm *tm_info;

  tm_info = localtime(&t);
  char formated_time[27] = {0};
  strftime(formated_time, 27, "%d/%m/%Y:%H:%M:%S %z", tm_info);
  char bytes_sent[20] = {0};
  if (log_data->bytes_sent > 0)
    snprintf(bytes_sent, 20, "%zu", log_data->bytes_sent);
  else
    bytes_sent[0] = '-';

  snprintf(buf, maxlen, "%s - - [%s] \"%s\" %d %s %zu\n", log_data->ip,
           formated_time, log_data->req_header, log_data->code, bytes_sent, log_data->duration);
}

#endif
