"""Shared setup for the test suite (pytest loads this file automatically).

Start your server first, then from the project root:

    pytest                                    # run every test
    pytest tests/test_head.py                 # one file
    pytest -k keepalive                       # tests whose name contains "keepalive"
    pytest -m "not slow"                      # skip the slow (timeout) tests
    pytest --port 8080 --path /about.html     # point it at another port / file
    pytest --root ./www                       # also compare bodies with files on disk
"""

import socket

import pytest
from http_raw import Connection, build_request


def pytest_addoption(parser):
    parser.addoption("--host", default="localhost", help="server host")
    parser.addoption("--port", default=6969, type=int, help="server port")
    parser.addoption(
        "--path",
        default="/index.html",
        help="URL path of a file that exists under the server root",
    )
    parser.addoption(
        "--root",
        default=None,
        help="server root directory (optional): lets tests compare "
        "response bodies with the real files",
    )
    parser.addoption(
        "--idle-timeout",
        default=21,
        type=float,
        help="max seconds to wait for the server to close an idle "
        "keep-alive connection",
    )


class Server:
    """Everything a test needs to know about the server under test."""

    def __init__(self, host, port, path, root, idle_timeout):
        self.host = host
        self.port = port
        self.path = path  # a file that exists
        self.missing = "/no-such-file-xyz.html"
        self.root = root
        self.idle_timeout = idle_timeout

    def connect(self, timeout=3.0):
        return Connection(self.host, self.port, timeout)

    def request(self, method, path, headers=None):
        """Send one request on a fresh connection and return the response."""
        headers = {"Connection": "close", **(headers or {})}
        with self.connect() as c:
            c.send(build_request(method, path, self.host, headers))
            return c.read_response(head_request=(method == "HEAD"))


@pytest.fixture(scope="session")
def server(pytestconfig):
    opt = pytestconfig.getoption
    s = Server(
        opt("--host"),
        opt("--port"),
        opt("--path"),
        opt("--root"),
        opt("--idle-timeout"),
    )
    try:
        socket.create_connection((s.host, s.port), timeout=2).close()
    except OSError:
        pytest.exit(
            f"Can't connect to {s.host}:{s.port} - is the server running?", returncode=2
        )
    return s
