"""Chunked request bodies (RFC 9112 sections 6.1, 6.3 and 7.1).

Most tests are "framing" tests: they send a chunked POST and then a normal
GET on the same connection. If the server reads exactly the chunked body,
the GET gets its own 200. If it reads too little or too much, the GET is
lost, mangled, or answered with a 400 - so these tests check body parsing
without the server having to echo the body back.

Options (defaults work without adding them to conftest.py):
    --max-body N   the server's body size limit in bytes (default 4 MiB)
"""

import time

import pytest
from http_raw import build_request

DEFAULT_MAX_BODY = 16 << 20

# Status codes that mean "I couldn't read or accept this request".
REJECTED = {400, 411, 413, 431, 501}


def chunked_post(server, chunks_bytes, extra_headers=None):
    """Headers of a chunked POST, followed by the given raw chunked body bytes."""
    headers = {"Transfer-Encoding": "chunked", **(extra_headers or {})}
    return build_request("POST", server.path, server.host, headers) + chunks_bytes


def encode_chunks(*pieces):
    """Encode byte strings as a chunked body, ending with the last chunk."""
    out = b""
    for p in pieces:
        out += f"{len(p):x}\r\n".encode() + p + b"\r\n"
    return out + b"0\r\n\r\n"


def assert_accepted(response, what="chunked POST"):
    assert response.status not in REJECTED and response.status < 500, (
        f"{what} was rejected with {response.status} {response.reason}"
    )


def post_then_get(server, post_bytes):
    """Send a POST and a GET in one write, return both responses."""
    with server.connect() as c:
        c.send(
            post_bytes
            + build_request("GET", server.path, server.host, {"Connection": "close"})
        )
        post = c.read_response()
        get = c.read_response()
    return post, get


@pytest.fixture(scope="session")
def max_body(pytestconfig):
    return pytestconfig.getoption("--max-body", DEFAULT_MAX_BODY)


# --------------------------------------------------------------- valid bodies


def test_single_chunk(server):
    post, get = post_then_get(server, chunked_post(server, encode_chunks(b"hello")))
    assert_accepted(post)
    assert get.status == 200, (
        "the GET after the chunked POST was not answered correctly"
    )


def test_several_chunks(server):
    body = encode_chunks(b"Hello", b", chunked ", b"world!")  # sizes 5, a, 6
    post, get = post_then_get(server, chunked_post(server, body))
    assert_accepted(post)
    assert get.status == 200


def test_uppercase_hex_size(server):
    body = b"A\r\n0123456789\r\n0\r\n\r\n"  # A = 10
    post, get = post_then_get(server, chunked_post(server, body))
    assert_accepted(post)
    assert get.status == 200


def test_chunk_extension_is_ignored(server):
    # RFC 9112 7.1.1: anything after ';' on the size line must be ignored
    body = b"5;name=value\r\nhello\r\n0\r\n\r\n"
    post, get = post_then_get(server, chunked_post(server, body))
    assert_accepted(post)
    assert get.status == 200


def test_trailer_section_is_consumed(server):
    # RFC 9112 7.1.2: header lines may follow the last chunk
    body = b"5\r\nhello\r\n0\r\nX-Checksum: abc\r\n\r\n"
    post, get = post_then_get(server, chunked_post(server, body))
    assert_accepted(post)
    assert get.status == 200, "trailer bytes were probably parsed as the next request"


def test_last_chunk_with_several_zeros(server):
    # last-chunk = 1*("0"): "000" is a valid size zero
    body = b"5\r\nhello\r\n000\r\n\r\n"
    post, get = post_then_get(server, chunked_post(server, body))
    assert_accepted(post)
    assert get.status == 200


def test_empty_chunked_body(server):
    post, get = post_then_get(server, chunked_post(server, b"0\r\n\r\n"))
    assert_accepted(post)
    assert get.status == 200


def test_transfer_encoding_value_is_case_insensitive(server):
    post, get = post_then_get(
        server,
        chunked_post(server, b"", {"Transfer-Encoding": "Chunked"})
        + encode_chunks(b"hello"),
    )
    assert_accepted(post)
    assert get.status == 200


# ------------------------------------------------------- split across reads

# Where to cut the request, as an offset relative to the start of the body.
SPLITS = {
    "before_body": 0,  # headers arrive alone
    "inside_size_line": 1,  # "5" | "\r\nHel..."
    "between_cr_lf": 2,  # "5\r" | "\nHel..."
    "inside_chunk_data": 5,  # "5\r\nHe" | "llo..."
    "before_last_chunk": 10,  # "...\r\n" | "0\r\n\r\n"
    "inside_terminator": 13,  # "...0\r\n\r" | "\n"
}


@pytest.mark.parametrize("cut", SPLITS.values(), ids=SPLITS.keys())
def test_body_split_across_reads(server, cut):
    body = encode_chunks(b"Hello")  # 5\r\nHello\r\n0\r\n\r\n
    head = chunked_post(server, b"")
    with server.connect() as c:
        c.send(head + body[:cut])
        time.sleep(0.3)  # make it a separate recv()
        c.send(
            body[cut:]
            + build_request("GET", server.path, server.host, {"Connection": "close"})
        )
        post = c.read_response()
        get = c.read_response()
    assert_accepted(post)
    assert get.status == 200


# ------------------------------------------------- pipelining after chunked

PIPELINE = {
    # second request fully in the same write
    "second_complete": (b"", None),
    # second request cut inside its headers
    "second_cut_in_headers": (
        b"Content-Le",
        b"ngth: 11\r\nConnection: close\r\n\r\nsecond body",
    ),
    # second request cut inside its body
    "second_cut_in_body": (
        b"Content-Length: 11\r\nConnection: close\r\n\r\nsecond",
        b" body",
    ),
}


@pytest.mark.parametrize("first_part,rest", PIPELINE.values(), ids=PIPELINE.keys())
def test_post_after_chunked_post(server, first_part, rest):
    first = chunked_post(server, encode_chunks(b"Hello", b", chunked ", b"world!"))
    second_head = f"POST {server.path} HTTP/1.1\r\nHost: {server.host}\r\n".encode()
    if rest is None:
        second = (
            build_request(
                "POST",
                server.path,
                server.host,
                {"Content-Length": "11", "Connection": "close"},
            )
            + b"second body"
        )
        pieces = [first + second]
    else:
        pieces = [first + second_head + first_part, rest]

    with server.connect() as c:
        for i, piece in enumerate(pieces):
            if i:
                time.sleep(0.3)
            c.send(piece)
        r1 = c.read_response()
        r2 = c.read_response()
    assert_accepted(r1, "first (chunked) POST")
    assert_accepted(r2, "second POST")


def test_two_chunked_posts_in_a_row(server):
    with server.connect() as c:
        c.send(
            chunked_post(server, encode_chunks(b"first"))
            + chunked_post(
                server, encode_chunks(b"second chunked"), {"Connection": "close"}
            )
        )
        r1 = c.read_response()
        r2 = c.read_response()
    assert_accepted(r1, "first chunked POST")
    assert_accepted(r2, "second chunked POST")


# --------------------------------------------------------------- size limits


def test_large_body_under_the_limit(server, max_body):
    size = min(1_310_720, max_body // 2)  # ~1.25 MiB, or half the limit
    chunk = b"a" * 16384
    pieces = [chunk] * (size // len(chunk)) + [b"b" * 1000]
    post, get = post_then_get(server, chunked_post(server, encode_chunks(*pieces)))
    assert_accepted(post, f"{size + 1000}-byte chunked POST")
    assert get.status == 200


def test_body_over_the_limit_returns_413(server, max_body):
    chunk = b"a" * 65536
    count = max_body // len(chunk) + 2  # just over the limit
    with server.connect(timeout=10) as c:
        c.send(chunked_post(server, b""))
        try:
            for _ in range(count):
                c.send(f"{len(chunk):x}\r\n".encode() + chunk + b"\r\n")
            c.send(b"0\r\n\r\n")
        except (BrokenPipeError, ConnectionResetError):
            pass  # server stopped reading: fine
        try:
            r = c.read_response()
        except ConnectionError as e:
            pytest.fail(
                "connection reset before the 413 could be read: the server "
                "closed while the client was still sending. Shut down the "
                "writing side and drain the socket before close() "
                f"('lingering close'). ({e})"
            )
    assert r.status == 413


def test_huge_chunk_size_is_rejected_early(server):
    # a size line claiming ~4 GB must be refused without waiting for the data
    with server.connect() as c:
        c.send(chunked_post(server, b"FFFFFFFF\r\nabc"))
        r = c.read_response()
    assert r.status in (400, 413)


# ------------------------------------------------------------ invalid bodies


def test_content_length_and_chunked_together_is_rejected(server):
    # RFC 9112 6.3: possible request smuggling, must be treated as an error
    req = chunked_post(server, encode_chunks(b"hello"), {"Content-Length": "5"})
    with server.connect() as c:
        c.send(req)
        r = c.read_response()
        assert r.status == 400
        assert c.wait_for_close(3), "server must close the connection after this error"


def test_chunked_not_last_is_rejected(server):
    # RFC 9112 6.3: chunked must be the final transfer coding of a request
    with server.connect() as c:
        c.send(
            chunked_post(
                server, encode_chunks(b"hello"), {"Transfer-Encoding": "chunked, gzip"}
            )
        )
        r = c.read_response()
    assert r.status == 400


def test_unknown_transfer_coding_returns_501(server):
    # RFC 9112 6.1: a coding the server doesn't understand -> 501.
    # "banana, chunked" keeps chunked last, so the body is still framed
    # (a lone "banana" would fall under the chunked-not-last rule: 400).
    with server.connect() as c:
        c.send(
            chunked_post(
                server,
                encode_chunks(b"hello"),
                {"Transfer-Encoding": "banana, chunked"},
            )
        )
        r = c.read_response()
    assert r.status == 501


def test_invalid_chunk_size_is_rejected(server):
    with server.connect() as c:
        c.send(chunked_post(server, b"zz\r\nhello\r\n0\r\n\r\n"))
        r = c.read_response()
    assert r.status == 400


def test_chunk_data_longer_than_size_is_rejected(server):
    # size says 3, but 5 bytes come before the \r\n
    with server.connect() as c:
        c.send(chunked_post(server, b"3\r\nhello\r\n0\r\n\r\n"))
        r = c.read_response()
    assert r.status == 400


@pytest.mark.slow
def test_truncated_body_times_out(server):
    # the client stops in the middle of a chunk: the server must not wait forever
    with server.connect() as c:
        c.send(chunked_post(server, b"10\r\nonly part"))
        assert c.wait_for_close(server.idle_timeout), (
            f"connection still open {server.idle_timeout} s after a truncated chunked body"
        )
