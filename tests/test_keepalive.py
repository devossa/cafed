"""Persistent connections (RFC 9112 section 9)."""

import pytest

from http_raw import build_request


def test_connection_stays_open_by_default(server):
    # HTTP/1.1: no Connection header means keep the connection open
    with server.connect() as c:
        c.send(build_request("GET", server.path, server.host))
        first = c.read_response()
        c.send(build_request("GET", server.path, server.host))   # same socket
        second = c.read_response()
    assert first.status == 200
    assert second.status == 200


def test_several_requests_in_a_row(server):
    with server.connect() as c:
        for i in range(5):
            c.send(build_request("GET", server.path, server.host))
            assert c.read_response().status == 200, f"request {i + 1} of 5 failed"


def test_pipelined_requests_in_one_write(server):
    # Both requests arrive in a single recv(): the server must keep the bytes
    # after the first request and answer the second one too.
    with server.connect() as c:
        c.send(build_request("GET", server.path, server.host)
               + build_request("GET", server.missing, server.host,
                               {"Connection": "close"}))
        first = c.read_response()
        second = c.read_response()
    assert first.status == 200
    assert second.status == 404


def test_connection_close_is_honored(server):
    with server.connect() as c:
        c.send(build_request("GET", server.path, server.host, {"Connection": "close"}))
        assert c.read_response().status == 200
        assert c.wait_for_close(3), "server kept the connection open after Connection: close"


def test_client_closing_does_not_break_server(server):
    # open a connection and drop it without sending anything
    with server.connect():
        pass
    # the server must still answer the next client
    assert server.request("GET", server.path).status == 200


@pytest.mark.slow
def test_idle_connection_is_closed(server):
    with server.connect() as c:
        c.send(build_request("GET", server.path, server.host))
        c.read_response()
        assert c.wait_for_close(server.idle_timeout), (
            f"idle connection still open after {server.idle_timeout} s "
            f"(no idle timeout? use --idle-timeout to change the wait)")
