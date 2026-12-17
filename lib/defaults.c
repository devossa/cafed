#ifndef _cafed_defaultsc
#define _cafed_defaultsc

#define PORT "6969"
#define BACKLOG 2
#define MAXREQLEN (16 << 10)
#define MAXREQHLEN 256
#define MAXRESLEN (64 << 10)
#define RESHEADLEN 128

#define MAXPATHLEN 256
#define MAXARGLEN 64
#define ROOT "static"
#define REQTIMEOUT 60 // sec
#define LOGSROOT "logs"

// ERRORS (should add more as i go)
#define REQ_URI_LONG 1
#define REQ_HEADER_LONG 2

#endif
