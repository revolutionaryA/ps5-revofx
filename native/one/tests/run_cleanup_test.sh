#!/bin/bash
# Host test of a tester build's start-up switch handling (native/one/cleanup.inc). Needs gcc or clang.
# -Wno-unused-result: glibc marks write() warn_unused_result; the console's libc does not, and the payload casts to void.
#   bash native/one/tests/run_cleanup_test.sh
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CC=${CC:-cc}
B=$(mktemp -d); trap 'rm -rf "$B"' EXIT
"$CC" -std=c11 -O1 -g -Wall -Wextra -Werror -Wno-unused-result -fsanitize=address,undefined -o "$B/cleanup_test" "$HERE/cleanup_test.c"
cd "$B" && ./cleanup_test
