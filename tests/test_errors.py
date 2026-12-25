"""Bad, oversized and hostile requests."""

from http_raw import build_request


def test_malformed_request_line_returns_400(server):
    with server.connect() as c:
        c.send(b"this is not http\r\n\r\n")
        r = c.read_response()
    assert r.status == 400


def test_request_without_version_returns_400(server):
    with server.connect() as c:
        c.send(b"GET /\r\nHost: localhost\r\n\r\n")
        r = c.read_response()
    assert r.status == 400


def test_huge_headers_rejected_with_431(server):
    # 431 Request Header Fields Too Large (RFC 6585 section 5)
    big = "a" * 100_000
    with server.connect() as c:
        c.send(build_request("GET", server.path, server.host, {"X-Big": big}))
        r = c.read_response()
    assert r.status == 431


def test_huge_uri_rejected(server):
    # 414 URI Too Long; 431 is also acceptable if the whole request line
    # doesn't fit in the server's header buffer
    with server.connect() as c:
        c.send(build_request("GET", "/" + "a" * 100_000, server.host))
        r = c.read_response()
    assert r.status in (414, 431)


def test_path_traversal_is_blocked(server):
    # raw socket on purpose: curl would clean up the ../ before sending
    with server.connect() as c:
        c.send(
            build_request(
                "GET",
                "/../../../../../../etc/passwd",
                server.host,
                {"Connection": "close"},
            )
        )
        data, _ = c.read_all()
    assert b"root:" not in data, "server returned /etc/passwd!"
