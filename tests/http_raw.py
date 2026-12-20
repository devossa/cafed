"""Small helpers to talk raw HTTP/1.1 to the server over a plain TCP socket.

We deliberately don't use `requests` or `http.client`: they hide exactly what
we want to test, such as extra bytes after a response, two responses arriving
in one read, or the server closing the connection early.
"""

import socket
from dataclasses import dataclass


@dataclass
class Response:
    status: int        # 200, 404, ...
    reason: str        # "OK", "Not Found", ...
    headers: dict      # header names are lowercased: {"content-length": "42", ...}
    body: bytes


def build_request(method, path, host="localhost", headers=None, body=b""):
    """Return the raw bytes of one HTTP/1.1 request."""
    lines = [f"{method} {path} HTTP/1.1", f"Host: {host}"]
    for name, value in (headers or {}).items():
        lines.append(f"{name}: {value}")
    head = "\r\n".join(lines) + "\r\n\r\n"
    return head.encode("latin-1") + body


def parse_response(data, head_request=False):
    """Parse ONE response from the start of `data`.

    Returns (response, leftover_bytes). The leftover is whatever comes after
    this response, e.g. the start of the next one on a keep-alive connection.
    Raises ValueError if `data` doesn't hold a complete response yet.
    """
    end = data.find(b"\r\n\r\n")
    if end == -1:
        raise ValueError("no complete header block yet (missing \\r\\n\\r\\n)")

    head = data[:end].decode("latin-1")
    rest = data[end + 4:]

    status_line, *header_lines = head.split("\r\n")
    parts = status_line.split(" ", 2)
    if len(parts) < 2 or not parts[0].startswith("HTTP/") or not parts[1].isdigit():
        raise ValueError(f"not an HTTP status line: {status_line!r}")
    status = int(parts[1])
    reason = parts[2] if len(parts) > 2 else ""

    headers = {}
    for line in header_lines:
        name, _, value = line.partition(":")
        headers[name.strip().lower()] = value.strip()

    # How long is the body? (RFC 9112 section 6.3)
    if head_request or status in (204, 304) or 100 <= status < 200:
        body = b""                                   # these never have a body
    elif "content-length" in headers:
        length = int(headers["content-length"])
        if len(rest) < length:
            raise ValueError(f"body incomplete: {len(rest)} of {length} bytes")
        body, rest = rest[:length], rest[length:]
    else:
        body, rest = rest, b""                       # body = everything until close

    return Response(status, reason, headers, body), rest


class Connection:
    """One TCP connection to the server, so tests can send several requests on it.

        with Connection(host, port) as c:
            c.send(build_request("GET", "/"))
            r = c.read_response()
    """

    def __init__(self, host, port, timeout=3.0):
        self.sock = socket.create_connection((host, port), timeout=timeout)
        self.buffer = b""          # bytes received but not used yet

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.sock.close()

    def send(self, data):
        self.sock.sendall(data)

    def read_response(self, head_request=False):
        """Read until one complete response is buffered, parse it, keep the rest.
        Raises TimeoutError or ConnectionError if it never arrives."""
        while True:
            try:
                response, self.buffer = parse_response(self.buffer, head_request)
                return response
            except ValueError:
                pass                                   # not complete yet: read more
            try:
                chunk = self.sock.recv(65536)
            except socket.timeout:
                raise TimeoutError(
                    f"no complete response after {self.sock.gettimeout()} s; "
                    f"buffered so far: {self.buffer[:200]!r}") from None
            if not chunk:
                raise ConnectionError(
                    f"server closed the connection before a complete response; "
                    f"buffered: {self.buffer[:200]!r}")
            self.buffer += chunk

    def read_all(self):
        """Read until the server closes (or goes silent for `timeout` seconds).
        Returns (all_bytes, closed_by_server)."""
        data = self.buffer
        self.buffer = b""
        while True:
            try:
                chunk = self.sock.recv(65536)
            except socket.timeout:
                return data, False
            if not chunk:
                return data, True
            data += chunk

    def wait_for_close(self, seconds):
        """True if the server closes this connection within `seconds`."""
        self.sock.settimeout(seconds)
        try:
            while True:
                if not self.sock.recv(65536):
                    return True
        except socket.timeout:
            return False
        except ConnectionResetError:
            return True
