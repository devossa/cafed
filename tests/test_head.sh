#!/usr/bin/env bash
# test_head.sh - check that a running HTTP server handles HEAD requests correctly.
#
# Usage:   ./test_head.sh [-t TESTS] [-l] [host] [port] [existing_path] [missing_path]
# Example: ./test_head.sh localhost 6969 /index.html
#          ./test_head.sh -t 5 localhost 6969 /index.html          # only test 5
#          ./test_head.sh -t nobody,keepalive localhost 6969       # tests by name
#          ./test_head.sh -l                                       # list the tests
#
#   -t TESTS  run only these tests: numbers or names, comma-separated
#   -l        list the available tests and exit
#
# Needs: bash, curl, awk, timeout (all standard on Debian/Ubuntu).
# Exit code: 0 if every check that ran passed, 1 otherwise.

set -u

TESTS=(status length type headers nobody keepalive notfound)
DESCS=(
    "HEAD returns the same status as GET"
    "HEAD Content-Length = size of the GET body"
    "HEAD Content-Type = GET Content-Type"
    "HEAD headers identical to GET headers (ignoring Date)"
    "no body bytes after the HEAD headers (raw socket)"
    "HEAD then GET on one keep-alive connection"
    "HEAD on a missing file: 404 + matching Content-Length"
)

list_tests() {
    for i in "${!TESTS[@]}"; do
        printf '  %d  %-10s %s\n' $((i + 1)) "${TESTS[$i]}" "${DESCS[$i]}"
    done
}

selected=""
while getopts "t:lh" opt; do
    case $opt in
        t) selected=$OPTARG ;;
        l) list_tests; exit 0 ;;
        *) sed -n '2,15p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
    esac
done
shift $((OPTIND - 1))

# Turn "-t 5,keepalive" into a set of test names; empty = run everything.
declare -A RUN=()
if [ -n "$selected" ]; then
    IFS=',' read -ra picks <<< "$selected"
    for p in "${picks[@]}"; do
        if [[ $p =~ ^[0-9]+$ ]] && [ "$p" -ge 1 ] && [ "$p" -le ${#TESTS[@]} ]; then
            RUN[${TESTS[$((p - 1))]}]=1
        elif printf '%s\n' "${TESTS[@]}" | grep -qx -- "$p"; then
            RUN[$p]=1
        else
            echo "Unknown test '$p'. Available tests:"; list_tests; exit 2
        fi
    done
fi
want() { [ ${#RUN[@]} -eq 0 ] || [ -n "${RUN[$1]:-}" ]; }

HOST=${1:-localhost}
PORT=${2:-6969}
FOUND=${3:-/index.html}
MISSING=${4:-/no-such-file-$$.html}
BASE="http://$HOST:$PORT"

pass=0
fail=0
ok()   { printf '  \033[32mPASS\033[0m %s\n' "$1"; pass=$((pass + 1)); }
ko()   { printf '  \033[31mFAIL\033[0m %s\n' "$1"; fail=$((fail + 1)); }
skip() { printf '  \033[33mSKIP\033[0m %s\n' "$1"; }

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

# Send raw request bytes over a plain TCP socket and save everything the
# server sends back until it closes the connection (or 3 seconds pass).
raw() {   # $1 = request (printf format string), $2 = output file
    if ! exec 3<>"/dev/tcp/$HOST/$PORT"; then
        return 1
    fi
    printf "$1" >&3
    timeout 3 cat <&3 > "$2"
    exec 3<&- 3>&-
}

# Byte length of the header block (up to and including the first \r\n\r\n),
# or 0 if the file contains no complete header block.
header_len() {   # $1 = file
    LC_ALL=C awk 'BEGIN { RS = "\r\n\r\n" }
                  NR == 1 { print length($0) + 4; exit }' "$1" |
    { read -r n; total=$(wc -c < "$1"); if [ "${n:-0}" -gt "$total" ]; then echo 0; else echo "$n"; fi; }
}

# Value of a header (case-insensitive name), without the trailing \r.
header() {   # $1 = file with headers, $2 = header name
    grep -i "^$2:" "$1" | head -n 1 | cut -d: -f2- | tr -d '\r' | sed 's/^ *//'
}

echo "Testing HEAD on $BASE  (existing: $FOUND, missing: $MISSING)"

# ---------------------------------------------------------------- baseline GET
# curl doesn't create its -o/-D files when nothing arrives, so create them first
: > "$tmp/get.h"; : > "$tmp/get.body"; : > "$tmp/head.h"
: > "$tmp/get404.h"; : > "$tmp/get404.body"; : > "$tmp/head404.h"

get_code=$(curl -s --max-time 5 -D "$tmp/get.h" -o "$tmp/get.body" -w '%{http_code}' "$BASE$FOUND")
if [ "$get_code" = "000" ]; then
    echo "Can't connect to $BASE - is the server running?"
    exit 1
fi
if [ "$get_code" != "200" ]; then
    echo "GET $FOUND returned $get_code, not 200 - pass a path to a file that exists."
    exit 1
fi
get_len=$(wc -c < "$tmp/get.body")
get_cl=$(header "$tmp/get.h" Content-Length)
if [ "$get_cl" != "$get_len" ]; then
    echo "Baseline GET $FOUND is broken: Content-Length is '${get_cl:-missing}' but $get_len body bytes arrived."
    echo "Fix GET first - every HEAD check compares against it."
    exit 1
fi
head_code=$(curl -s --max-time 5 -I -D "$tmp/head.h" -o /dev/null -w '%{http_code}' "$BASE$FOUND")

# ------------------------------------------------------------- 1. status code
if want status; then
    if [ "$head_code" = "200" ]; then
        ok "HEAD $FOUND returns 200 (same as GET)"
    else
        ko "HEAD $FOUND returned $head_code, GET returned 200"
    fi
fi

# ------------------------------------------------------ 2. Content-Length
if want length; then
    head_cl=$(header "$tmp/head.h" Content-Length)
    if [ "$head_cl" = "$get_len" ]; then
        ok "HEAD Content-Length ($head_cl) = size of GET body ($get_len)"
    else
        ko "HEAD Content-Length is '${head_cl:-missing}', GET body is $get_len bytes"
    fi
fi

# --------------------------------------------------------- 3. Content-Type
if want type; then
    get_ct=$(header "$tmp/get.h" Content-Type)
    head_ct=$(header "$tmp/head.h" Content-Type)
    if [ -n "$head_ct" ] && [ "$head_ct" = "$get_ct" ]; then
        ok "HEAD Content-Type matches GET ($head_ct)"
    else
        ko "Content-Type differs: HEAD '${head_ct:-missing}', GET '${get_ct:-missing}'"
    fi
fi

# ------------------------------------- 4. same headers as GET (except Date)
if want headers; then
    grep -iv '^date:' "$tmp/get.h"  | tr -d '\r' | sed '/^$/d' | sort > "$tmp/get.sorted"
    grep -iv '^date:' "$tmp/head.h" | tr -d '\r' | sed '/^$/d' | sort > "$tmp/head.sorted"
    if diff -q "$tmp/get.sorted" "$tmp/head.sorted" > /dev/null; then
        ok "HEAD headers are identical to GET headers (ignoring Date)"
    else
        ko "HEAD headers differ from GET headers (< GET, > HEAD):"
        diff "$tmp/get.sorted" "$tmp/head.sorted" | grep '^[<>]' | sed 's/^/         /'
    fi
fi

# --------------------------------------------- 5. no body bytes after HEAD
if want nobody; then
    if raw "HEAD $FOUND HTTP/1.1\r\nHost: $HOST\r\nConnection: close\r\n\r\n" "$tmp/raw1"; then
        total=$(wc -c < "$tmp/raw1")
        hlen=$(header_len "$tmp/raw1")
        if [ "$hlen" -eq 0 ]; then
            ko "raw HEAD: no complete header block received (missing \\r\\n\\r\\n?)"
        elif [ "$total" -eq "$hlen" ]; then
            ok "raw HEAD: server sent headers only, no body bytes"
        else
            ko "raw HEAD: server sent $((total - hlen)) body bytes after the headers"
        fi
    else
        ko "raw HEAD: could not open a TCP connection"
    fi
fi

# -------------------------- 6. keep-alive: HEAD then GET on one connection
if want keepalive; then
    # If HEAD wrongly sends a body, those bytes end up where the GET response
    # should start, and the client mixes up the two responses.
    if raw "HEAD $FOUND HTTP/1.1\r\nHost: $HOST\r\n\r\nGET $FOUND HTTP/1.1\r\nHost: $HOST\r\nConnection: close\r\n\r\n" "$tmp/raw2"; then
        h1=$(header_len "$tmp/raw2")
        if [ "$h1" -eq 0 ]; then
            ko "keep-alive: no complete header block in the first response"
        else
            tail -c +$((h1 + 1)) "$tmp/raw2" > "$tmp/second"
            if [ ! -s "$tmp/second" ]; then
                if head -c "$h1" "$tmp/raw2" | grep -qi '^connection: *close'; then
                    skip "keep-alive: server closed after HEAD (it sent Connection: close)"
                else
                    ko "keep-alive: server closed after HEAD without sending Connection: close"
                fi
            elif [ "$(head -c 5 "$tmp/second")" != "HTTP/" ]; then
                ko "keep-alive: bytes after the HEAD headers are not the next response (body sent for HEAD?)"
            else
                h2=$(header_len "$tmp/second")
                body2=$(( $(wc -c < "$tmp/second") - h2 ))
                if [ "$h2" -gt 0 ] && [ "$body2" -eq "$get_len" ]; then
                    ok "keep-alive: GET after HEAD on the same connection got the full $get_len-byte body"
                else
                    ko "keep-alive: GET after HEAD got $body2 body bytes, expected $get_len"
                fi
            fi
        fi
    else
        ko "keep-alive: could not open a TCP connection"
    fi
fi

# ------------------------------------------------- 7. HEAD on a missing file
if want notfound; then
    get404=$(curl -s --max-time 5 -D "$tmp/get404.h" -o "$tmp/get404.body" -w '%{http_code}' "$BASE$MISSING")
    head404=$(curl -s --max-time 5 -I -D "$tmp/head404.h" -o /dev/null -w '%{http_code}' "$BASE$MISSING")
    if [ "$head404" = "$get404" ] && [ "$head404" = "404" ]; then
        ok "HEAD $MISSING returns 404 (same as GET)"
    else
        ko "missing file: HEAD returned $head404, GET returned $get404 (expected 404 for both)"
    fi
    cl404=$(header "$tmp/head404.h" Content-Length)
    len404=$(wc -c < "$tmp/get404.body")
    if [ "$cl404" = "$len404" ]; then
        ok "HEAD 404 Content-Length ($cl404) = size of GET 404 body"
    else
        ko "HEAD 404 Content-Length is '${cl404:-missing}', GET 404 body is $len404 bytes"
    fi
fi

# -------------------------------------------------------------------- summary
echo
echo "$pass passed, $fail failed"
[ "$fail" -eq 0 ]
