"""Basic GET behaviour."""

import os

import pytest


def test_existing_file_returns_200(server):
    r = server.request("GET", server.path)
    assert r.status == 200


def test_content_length_matches_body(server):
    r = server.request("GET", server.path)
    assert "content-length" in r.headers, "response has no Content-Length header"
    assert int(r.headers["content-length"]) == len(r.body)


def test_has_content_type(server):
    r = server.request("GET", server.path)
    assert r.headers.get("content-type"), "response has no Content-Type header"


def test_html_file_is_served_as_html(server):
    if not server.path.endswith((".html", ".htm")):
        pytest.skip("--path is not an .html file")
    r = server.request("GET", server.path)
    assert r.headers.get("content-type", "").startswith("text/html")


def test_body_matches_file_on_disk(server):
    if server.root is None:
        pytest.skip("pass --root DIR to compare the body with the real file")
    with open(os.path.join(server.root, server.path.lstrip("/")), "rb") as f:
        expected = f.read()
    r = server.request("GET", server.path)
    assert r.body == expected


def test_missing_file_returns_404(server):
    r = server.request("GET", server.missing)
    assert r.status == 404


def test_404_content_length_matches_body(server):
    r = server.request("GET", server.missing)
    assert int(r.headers.get("content-length", -1)) == len(r.body)
