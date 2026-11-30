#!/bin/sh
# Host build: forbidden-header grep, then a clang Release -Werror build
# (no ASan) when clang is on PATH, then gcc Release and ASan/UBSan with ctest.
set -eu

ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
cd "$ROOT"

# /usr/bin/cc is clang here, and its ASan runtime is not installed.
# gcc provides libasan and libubsan.
export CC=gcc

if [ -d app ]; then
    paths="core app"
else
    paths="core"
fi

status=0
# shellcheck disable=SC2086
grep -RInE --include='*.c' --include='*.h' \
    '#include[[:space:]]*[<"](esp_|driver/|freertos/|soc/|hal/)' \
    $paths || status=$?
if [ "$status" -eq 0 ]; then
    echo "ERROR: forbidden ESP-IDF/FreeRTOS headers in core/app" >&2
    exit 1
fi
if [ "$status" -gt 1 ]; then
    echo "ERROR: header grep failed (exit $status)" >&2
    exit "$status"
fi
echo "forbidden-header check: ok ($paths)"

ctest_rc=0

build_one() {
    dir=$1
    shift
    echo "== configure $dir =="
    cmake -S "$ROOT" -B "$dir" -G Ninja "$@"
    echo "== build $dir =="
    cmake --build "$dir"
    echo "== ctest $dir =="
    # demod_snr and demod_offsets are known red. Do not skip them; record
    # the failure and keep going so selftest still runs.
    if ! ctest --test-dir "$dir" --output-on-failure --verbose; then
        ctest_rc=1
    fi
}

rm -rf "$ROOT/build/release" "$ROOT/build/asan" "$ROOT/build/clang"

# Compile with clang before ctest. demod_snr and demod_offsets stay red
# and must not hide a clang -Werror failure. This tree has no ASan runtime
# for clang, so the sanitizer build stays on gcc below.
if command -v clang >/dev/null 2>&1; then
    echo "== configure build/clang =="
    CC=clang cmake -S "$ROOT" -B "$ROOT/build/clang" -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_C_FLAGS="-Wall -Wextra -Werror"
    echo "== build build/clang =="
    cmake --build "$ROOT/build/clang"
else
    echo "clang not on PATH; skipping build/clang"
fi

build_one "$ROOT/build/release" -DCMAKE_BUILD_TYPE=Release

build_one "$ROOT/build/asan" \
    -DCMAKE_BUILD_TYPE=Debug \
    -DCMAKE_C_FLAGS="-Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer -g" \
    -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined"

echo "== selftest --quick =="
set +e
"$ROOT/build/release/eczas-host" selftest --quick
self_rc=$?
set -e
echo "selftest --quick exit $self_rc"
if [ "$self_rc" -ne 0 ] && [ "$self_rc" -ne 2 ]; then
    echo "ERROR: selftest --quick exit $self_rc (want 0 or 2)" >&2
    exit 1
fi
if [ "$ctest_rc" -ne 0 ]; then
    echo "ci_host: ctest failed. demod_snr and demod_offsets are the known T03 gaps and are not skipped. selftest exit $self_rc." >&2
    exit 1
fi
echo "ci_host: ok"
