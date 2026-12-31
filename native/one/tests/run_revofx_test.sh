#!/bin/bash
# Host test of RevoFX pure 30fps native ultra-quality mode (REVO_QUALITY_ONLY=1, G6_FSR4_F4=1) under ASan + UBSan.
#   bash native/one/tests/run_revofx_test.sh
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CXX=${CXX:-c++}
B=$(mktemp -d); trap 'rm -rf "$B"' EXIT
"$CXX" -std=c++20 -O1 -g -mavx2 -Wall -Wextra -Werror -Wno-unused-function \
    -DREVO_QUALITY_ONLY=1 -DG6_FSR4_F4=1 \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -o "$B/revofx_test" "$HERE/revofx_test.cpp" -lm
"$B/revofx_test"

"$CXX" -std=c++20 -O1 -g -Wall -Wextra -Werror \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -o "$B/revo31_test" "$HERE/revo31_test.cpp"
mkdir "$B/store"
"$B/revo31_test" "$B/store"
