#!/bin/sh
# Unit tests for the clock logic (runs on Linux/macOS with a C compiler).
set -eu
cd "$(dirname "$0")/.."
mkdir -p build
cc -Wall -Wextra -O2 -o build/test_clogic tests/test_clogic.c src/clogic.c -lm
./build/test_clogic
