"""Conditional GET: Last-Modified / If-Modified-Since -> 304 Not Modified.

RFC 9110: 8.8.2 (Last-Modified), 13.1.3 (If-Modified-Since),
15.4.5 (304 Not Modified), 5.6.7 (date formats).

Tests that change a file's modification time need --root, and restore
the original time afterwards.
"""

import os
from email.utils import formatdate, parsedate_to_datetime

import pytest
from http_raw import build_request

OLD_DATE = "Thu, 01 Jan 1970 00:00:00 GMT"


def last_modified(server):
    """Fetch the file once and return its Last-Modified value."""
    r = server.request("GET", server.path)
    assert r.status == 200
    value = r.headers.get("last-modified")
    assert value, "GET response has no Last-Modified header"
    return value


def get_with(server, date, method="GET"):
    return server.request(method, server.path, {"If-Modified-Since": date})


def file_on_disk(server):
    if server.root is None:
        pytest.skip("pass --root DIR to run tests that look at the real file")
    return os.path.join(server.root, server.path.lstrip("/"))


# ------------------------------------------------------------ Last-Modified


def test_get_has_last_modified(server):
    last_modified(server)


def test_last_modified_is_a_valid_http_date(server):
    value = last_modified(server)
    # IMF-fixdate: "Sun, 06 Nov 1994 08:49:37 GMT" - always GMT, fixed layout
    assert value.endswith(" GMT"), f"not in GMT: {value!r}"
    try:
        parsedate_to_datetime(value)
    except (TypeError, ValueError):
        pytest.fail(f"Last-Modified is not a valid HTTP date: {value!r}")


def test_last_modified_matches_file_mtime(server):
    path = file_on_disk(server)
    sent = parsedate_to_datetime(last_modified(server)).timestamp()
    assert int(sent) == int(os.stat(path).st_mtime), (
        "Last-Modified doesn't match the file's modification time "
        "(local time instead of UTC?)"
    )


def test_head_has_same_last_modified(server):
    head = server.request("HEAD", server.path)
    assert head.headers.get("last-modified") == last_modified(server)


# ------------------------------------------------------- 304 Not Modified


def test_same_date_returns_304(server):
    assert get_with(server, last_modified(server)).status == 304


def test_head_with_same_date_returns_304(server):
    assert get_with(server, last_modified(server), "HEAD").status == 304


def test_304_has_no_body(server):
    # read everything the server sends: nothing may follow the headers
    with server.connect() as c:
        c.send(
            build_request(
                "GET",
                server.path,
                server.host,
                {"If-Modified-Since": last_modified(server), "Connection": "close"},
            )
        )
        data, _ = c.read_all()
    end = data.find(b"\r\n\r\n")
    assert data.startswith(b"HTTP/1.1 304"), f"expected a 304, got {data[:40]!r}"
    extra = data[end + 4 :]
    assert extra == b"", f"server sent {len(extra)} body bytes after the 304 headers"


def test_get_after_304_on_same_connection(server):
    # if the 304 wrongly carries a body, it's read as the start of the next response
    lm = last_modified(server)
    full = server.request("GET", server.path)
    with server.connect() as c:
        c.send(
            build_request("GET", server.path, server.host, {"If-Modified-Since": lm})
            + build_request("GET", server.path, server.host, {"Connection": "close"})
        )
        first = c.read_response()
        second = c.read_response()
    assert first.status == 304
    assert second.status == 200
    assert second.body == full.body


def test_later_date_returns_304(server):
    # a date after the file's mtime also means "not modified since"
    lm = parsedate_to_datetime(last_modified(server)).timestamp()
    later = formatdate(lm + 60, usegmt=True)
    assert get_with(server, later).status == 304


def test_asctime_date_format_is_accepted(server):
    # RFC 9110 5.6.7: recipients MUST accept the two obsolete formats too.
    # asctime: "Sun Nov  6 08:49:37 1994"
    lm = parsedate_to_datetime(last_modified(server))
    asctime = lm.strftime("%a %b ") + f"{lm.day:2d}" + lm.strftime(" %H:%M:%S %Y")
    assert get_with(server, asctime).status == 304, f"date sent: {asctime!r}"


# --------------------------------------------------------- 200 after all


def test_older_date_returns_200_with_body(server):
    r = get_with(server, OLD_DATE)
    assert r.status == 200
    assert len(r.body) == int(r.headers["content-length"]) > 0


def test_invalid_date_is_ignored(server):
    # RFC 9110 13.1.3: an invalid date MUST be ignored -> normal 200
    assert get_with(server, "banana").status == 200


def test_empty_date_is_ignored(server):
    assert get_with(server, "").status == 200


def test_only_get_and_head_are_conditional(server):
    # RFC 9110 13.1.3: ignored for methods other than GET and HEAD
    r = get_with(server, last_modified(server), "POST")
    assert r.status != 304


def test_missing_file_is_still_404(server):
    r = server.request("GET", server.missing, {"If-Modified-Since": OLD_DATE})
    assert r.status == 404


def test_modified_file_returns_200(server):
    path = file_on_disk(server)
    lm = last_modified(server)
    st = os.stat(path)
    try:
        # pretend the file was edited 10 s after the date the client has
        new_mtime = parsedate_to_datetime(lm).timestamp() + 10
        os.utime(path, (st.st_atime, new_mtime))
        r = get_with(server, lm)
        assert r.status == 200, "file changed after the client's date, but got 304"
        assert r.headers.get("last-modified") != lm, "Last-Modified didn't change"
    finally:
        os.utime(path, (st.st_atime, st.st_mtime))  # put the original time back
