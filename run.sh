#!/usr/bin/env bash
# run.sh: build and start the server
set -e
clear
gcc -std=c99 -Wall -Werror -Wwrite-strings -Wextra -g -fsanitize=address,undefined -fno-omit-frame-pointer main.c -o cafed
exec ./cafed -p 6969 -r ./static
