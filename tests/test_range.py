"""Range requests -> 206 Partial Content / 416 Range Not Satisfiable.

RFC 9110 section 14 (Range Requests), 15.3.7 (206), 15.5.17 (416).

Every 206 is checked three ways: Content-Range says which bytes, Content-Length
says how many, and the body must be exactly those bytes of the real file.
"""

import re

import pytest
from http_raw import build_request


@pytest.fixture(scope="module")
def full(server):
    """The complete file, as served by a normal GET."""
    r = server.request("GET", server.path)
    assert r.status == 200
    if len(r.body) < 30:
        pytest.skip("--path file is too small for range tests (need >= 30 bytes)")
    return r.body


def get_range(server, value, method="GET", path=None):
    return server.request(method, path or server.path, {"Range": value})


def parse_content_range(value):
    """'bytes 0-99/187' -> (0, 99, 187)"""
    m = re.fullmatch(r"bytes (\d+)-(\d+)/(\d+|\*)", value or "")
    assert m, f"malformed Content-Range: {value!r}"
    first, last, total = m.groups()
    return int(first), int(last), total


def assert_partial(r, full, first, last):
    """A correct single-part 206 for bytes first..last (inclusive)."""
    assert r.status == 206, f"expected 206, got {r.status} {r.reason}"
    assert "content-range" in r.headers, "206 without Content-Range (it's required)"
    got_first, got_last, total = parse_content_range(r.headers["content-range"])
    assert (got_first, got_last) == (first, last), (
        f"Content-Range is {got_first}-{got_last}, expected {first}-{last}"
    )
    assert total == str(len(full)), (
        f"total size in Content-Range is {total}, file is {len(full)}"
    )
    length = last - first + 1
    assert int(r.headers.get("content-length", -1)) == length, (
        f"Content-Length should be the part's size ({length}), "
        f"got {r.headers.get('content-length')}"
    )
    assert r.body == full[first : last + 1], (
        "body is not the requested bytes of the file"
    )


def assert_full_200(r, full):
    assert r.status == 200, f"expected a normal 200 (Range ignored), got {r.status}"
    assert "content-range" not in r.headers, "a 200 must not have Content-Range"
    assert r.body == full


def assert_416(r, full):
    assert r.status == 416, f"expected 416, got {r.status} {r.reason}"
    assert r.headers.get("content-range") == f"bytes */{len(full)}", (
        f"416 should carry Content-Range: bytes */{len(full)}, "
        f"got {r.headers.get('content-range')!r}"
    )
    assert int(r.headers.get("content-length", -1)) == len(r.body)


# ------------------------------------------------------------ normal ranges


def test_first_bytes(server, full):
    assert_partial(get_range(server, "bytes=0-9"), full, 0, 9)


def test_middle_bytes(server, full):
    assert_partial(get_range(server, "bytes=10-19"), full, 10, 19)


def test_single_byte(server, full):
    assert_partial(get_range(server, "bytes=0-0"), full, 0, 0)


def test_last_byte_by_position(server, full):
    n = len(full)
    assert_partial(get_range(server, f"bytes={n - 1}-{n - 1}"), full, n - 1, n - 1)


def test_open_ended_range(server, full):
    # "bytes=20-" = from byte 20 to the end
    assert_partial(get_range(server, "bytes=20-"), full, 20, len(full) - 1)


def test_suffix_range(server, full):
    # "bytes=-10" = the last 10 bytes
    n = len(full)
    assert_partial(get_range(server, "bytes=-10"), full, n - 10, n - 1)


def test_whole_file_as_range(server, full):
    assert_partial(
        get_range(server, f"bytes=0-{len(full) - 1}"), full, 0, len(full) - 1
    )


# # ----------------------------------------------------- ranges past the end


def test_end_past_the_file_is_clamped(server, full):
    assert_partial(get_range(server, "bytes=10-999999"), full, 10, len(full) - 1)


def test_suffix_longer_than_file_returns_whole_file(server, full):
    assert_partial(
        get_range(server, f"bytes=-{len(full) * 10}"), full, 0, len(full) - 1
    )


def test_start_at_file_size_is_416(server, full):
    assert_416(get_range(server, f"bytes={len(full)}-"), full)


# def test_start_past_file_size_is_416(server, full):
#     assert_416(get_range(server, f"bytes={len(full) + 100}-{len(full) + 200}"), full)


# def test_zero_length_suffix_is_416(server, full):
#     assert_416(get_range(server, "bytes=-0"), full)


# # ---------------------------------------------- invalid -> Range is ignored


def test_end_before_start_is_ignored(server, full):
    assert_full_200(get_range(server, "bytes=20-10"), full)


@pytest.mark.parametrize(
    "value", ["bytes=abc", "bytes=", "bytes=1-2-3", "bytes=--5", "0-10", "bytes 0-10"]
)
def test_malformed_range_is_ignored(server, full, value):
    assert_full_200(get_range(server, value), full)


def test_unknown_unit_is_ignored(server, full):
    assert_full_200(get_range(server, "items=0-5"), full)


def test_huge_numbers_dont_break_the_server(server, full):
    r = get_range(server, "bytes=99999999999999999999999-")
    assert r.status in (200, 416), f"got {r.status}"
    assert server.request("GET", server.path).status == 200, "server broken afterwards"


# # ------------------------------------------------- methods and other cases


def test_head_ignores_range(server, full):
    # RFC 9110 14.2: range handling is only defined for GET
    r = get_range(server, "bytes=0-9", method="HEAD")
    assert r.status == 200
    assert "content-range" not in r.headers


def test_post_ignores_range(server, full):
    r = get_range(server, "bytes=0-9", method="POST")
    assert r.status != 206


def test_range_on_missing_file_is_404(server, full):
    assert get_range(server, "bytes=0-9", path=server.missing).status == 404


def test_normal_200_advertises_accept_ranges(server, full):
    r = server.request("GET", server.path)
    assert r.headers.get("accept-ranges") == "bytes", (
        "send Accept-Ranges: bytes so clients know ranges are supported"
    )


# TODO: Add support for multipart/byteranges
# def test_multiple_ranges_are_consistent(server, full):
#     # The server may answer with multipart/byteranges, a 200 with the whole
#     # file, or a single 206 - but whatever it sends must be self-consistent.
#     r = get_range(server, "bytes=0-4,10-14")
#     assert r.status in (200, 206), f"got {r.status}"
#     if r.status == 200:
#         assert r.body == full
#     elif r.headers.get("content-type", "").startswith("multipart/byteranges"):
#         assert b"Content-Range: bytes 0-4/" in r.body
#     else:
#         first, last, _ = parse_content_range(r.headers.get("content-range"))
#         assert r.body == full[first : last + 1]


# # ------------------------------------------------- framing and keep-alive


def test_206_sends_no_extra_bytes(server, full):
    with server.connect() as c:
        c.send(
            build_request(
                "GET",
                server.path,
                server.host,
                {"Range": "bytes=0-9", "Connection": "close"},
            )
        )
        data, _ = c.read_all()
    end = data.find(b"\r\n\r\n")
    assert data.startswith(b"HTTP/1.1 206"), f"expected 206, got {data[:40]!r}"
    body = data[end + 4 :]
    assert len(body) == 10, f"server sent {len(body)} body bytes for a 10-byte range"


def test_two_ranges_on_one_connection(server, full):
    with server.connect() as c:
        c.send(
            build_request("GET", server.path, server.host, {"Range": "bytes=0-9"})
            + build_request(
                "GET",
                server.path,
                server.host,
                {"Range": "bytes=10-19", "Connection": "close"},
            )
        )
        first = c.read_response()
        second = c.read_response()
    assert_partial(first, full, 0, 9)
    assert_partial(second, full, 10, 19)


def test_request_after_416_on_same_connection(server, full):
    with server.connect() as c:
        c.send(
            build_request(
                "GET", server.path, server.host, {"Range": f"bytes={len(full)}-"}
            )
            + build_request("GET", server.path, server.host, {"Connection": "close"})
        )
        first = c.read_response()
        second = c.read_response()
    assert first.status == 416
    assert second.status == 200 and second.body == full
