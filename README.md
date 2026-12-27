# C Web Server

An HTTP/1.1 web server written from scratch in C, as a learning project in systems programming: sockets, syscalls, memory management, concurrency and the HTTP protocol.

## Goals

- Understand what happens underneath web servers like nginx or Go's `net/http`
- Learn Linux systems programming hands-on
- Write C that is correct and robust, and free of leaks and memory errors

## Disclaimer

AI was used to create test files and as a chatbot to ask questions about implementation or general stuff, it never has direct access to this code and has never written a single line in this project.

## Building

```sh
alias gcc99="gcc -std=c99 -Wall -Werror -Wwrite-strings -g -fsanitize=address,undefined -fno-omit-frame-pointer"
# I include the other .c files into the main.c to avoid having to pass each one in
gcc99 main.c -o cafed
```

## Running

```sh
./cafed
```

## Test coverage

All test files are written in python (by an LLM) and are grouped in the `tests` folder
![Last execution of the tests](docs/images/tests.png)

## Roadmap

-- This road map was generated with the help of an LLM

### Stage 1: Bare minimum

- [x] Listen on a configurable port (from a command-line argument)
- [x] Accept one connection at a time, handle it, close it
- [x] Read the raw request and parse the request line (method, path, HTTP version)
- [x] Answer `GET /` with a hardcoded response, a valid status line and headers (`Content-Type`, `Content-Length`)
- [x] Return `404` for anything else

### Stage 2: Static file server

- [x] Serve files from a root directory
  - [x] Default value of `static`
  - [x] Dynamically set the root directory location
- [x] Map URL paths to file paths
  - [x] `index.html` as a default for directories
- [x] Set `Content-Type` from the file extension (html, css, js, png, jpg, txt…)
- [x] Correct status codes: `200`, `400`, `403`, `404`, `405`, `500`
- [x] Block path traversal (`/../../etc/passwd` must not work)
- [x] Stream files larger than the buffer (read and send in chunks)
- [x] Parse headers into a structure
- [x] Handle requests that arrive split across several `read()` calls

### Stage 3: Robustness

- [x] Limits on request line length, header count and header size (`400` / `413` / `431`)
- [x] Read timeouts, so idle clients can't hang the server
- [x] Handle `SIGPIPE` and broken connections without crashing
- [ ] Clean shutdown on Ctrl+C (close sockets, free memory)
- [x] Access log (client IP, method, path, status, bytes, duration)
  - [ ] Error log maybe ?
- [x] Zero leaks or errors under Valgrind / AddressSanitizer

### Stage 4: Concurrency

#### Ignoring this for now and coming back to it later.

- [x] Fork per connection
- [ ] Thread per connection
- [ ] Fixed thread pool with a work queue
- [ ] Single-threaded event loop with `epoll` and non-blocking sockets
- [ ] Benchmark each model with `wrk` or `ab` and record the results

### Stage 5: Fuller HTTP/1.1

- [x] Keep-alive / persistent connections
- [x] `HEAD` requests
- [x] `POST` with a body read from `Content-Length`
  - [ ] buffering the post body but not using it yet
- [x] Chunked transfer encoding
  - [x] Receiving
  - [ ] Sending (i'm tired of chunking atp, will come back to it later)
- [x] `If-Modified-Since` / `Last-Modified` → `304 Not Modified`
- [x] Range requests → `206 Partial Content`
- [x] Directory listing when there's no `index.html`

### Stage 6: Stretch goals

- [x] Config file (port, root, logging, worker count)
- [ ] Reverse proxy mode (forward requests to a backend)
- [ ] CGI or FastCGI support
- [ ] Gzip compression via zlib
- [ ] TLS via OpenSSL or mbedTLS
- [x] Zero-copy file serving with `sendfile()`
  - [ ] Handle `SIGPIPE`
- [ ] Virtual hosts based on the `Host` header

## Testing

- `curl -v http://localhost:<port>/` for normal requests
- `nc localhost <port>` to send malformed requests by hand

## References

- [RFC 9112: HTTP/1.1](https://www.rfc-editor.org/rfc/rfc9112)
- [RFC 9110: HTTP Semantics](https://www.rfc-editor.org/rfc/rfc9110)
- [Beej's Guide to Network Programming](https://beej.us/guide/bgnet/)
- _Computer Systems: A Programmer's Perspective_ (Bryant & O'Hallaron)
- _The Linux Programming Interface_ (Michael Kerrisk)
