#ifndef _cafed_defaultsc
#define _cafed_defaultsc

#define PORT "6969"
#define BACKLOG 2
#define MAXREQLEN (16 << 10)
#define MAXREQHLEN 256
#define MAXRESLEN (64 << 10) // 64Kb
#define RESHEADLEN (1 << 10)
#define MAXBODYLEN ((ssize_t)16 << 20) // 16Mb

#define MAXPATHLEN 256
#define MAXARGLEN 64
#define ROOT "static"
#define REQTIMEOUT 10 // sec
#define LOGSROOT "logs"

#endif
