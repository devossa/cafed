"""HEAD must return exactly what GET would, minus the body (RFC 9110 section 9.3.2)."""

from http_raw import build_request


def test_head_status_matches_get(server):
    assert server.request("HEAD", server.path).status == 200


def test_head_content_length_is_size_of_get_body(server):
    get = server.request("GET", server.path)
    head = server.request("HEAD", server.path)
    assert "content-length" in head.headers, "HEAD response has no Content-Length"
    assert int(head.headers["content-length"]) == len(get.body)


def test_head_content_type_matches_get(server):
    get = server.request("GET", server.path)
    head = server.request("HEAD", server.path)
    assert head.headers.get("content-type") == get.headers.get("content-type")


def test_head_headers_identical_to_get(server):
    get = server.request("GET", server.path).headers
    head = server.request("HEAD", server.path).headers
    get.pop("date", None)        # the date may tick between the two requests
    head.pop("date", None)
    assert head == get


def test_head_sends_no_body(server):
    # read EVERYTHING the server sends; anything after the headers is a bug
    with server.connect() as c:
        c.send(build_request("HEAD", server.path, server.host, {"Connection": "close"}))
        data, _ = c.read_all()
    end = data.find(b"\r\n\r\n")
    assert end != -1, f"no complete header block in: {data[:200]!r}"
    extra = data[end + 4:]
    assert extra == b"", f"server sent {len(extra)} body bytes after the HEAD headers"


def test_head_then_get_on_same_connection(server):
    # If HEAD wrongly sends a body, those bytes are read as the start of the
    # GET response, and the client sees garbage.
    get_body = server.request("GET", server.path).body
    with server.connect() as c:
        c.send(build_request("HEAD", server.path, server.host)
               + build_request("GET", server.path, server.host, {"Connection": "close"}))
        head = c.read_response(head_request=True)
        get = c.read_response()
    assert head.status == 200
    assert get.status == 200
    assert get.body == get_body


def test_head_on_missing_file_returns_404(server):
    assert server.request("HEAD", server.missing).status == 404


def test_head_404_content_length_matches_get_404(server):
    get = server.request("GET", server.missing)
    head = server.request("HEAD", server.missing)
    assert int(head.headers.get("content-length", -1)) == len(get.body)
