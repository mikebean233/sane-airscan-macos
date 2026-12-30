#!/bin/sh
# Run test-fd-leak once per SANE backend and report the ones that leak.
#
# Usage: ./test-fd-leak.sh [backend ...]
#
# With no arguments, tests every backend in the installed dll.conf plus
# dll.d. Builds test-fd-leak first if needed. Each backend runs alone in
# its own throwaway config directory, with a 60-second limit, ten at a
# time.
#
# Output, one line per backend that is not clean:
#   LEAK <backend>: +<pipes> pipes, +<sockets> sockets over 3 cycles
#   FAIL <backend>: exit status <n>   (crashed, hung, or failed sane_init)
# A backend that returns to its starting counts prints nothing.
# See PORTING.md for what was found with Homebrew's sane-backends.

set -eu

HERE="$(cd "$(dirname "$0")" && pwd)"
BIN="$HERE/test-fd-leak"
CONF="$(pkg-config --variable=prefix sane-backends)/etc/sane.d"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/test-fd-leak.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
JOBS=10

if [ ! -x "$BIN" ] || [ "$HERE/test-fd-leak.c" -nt "$BIN" ]; then
    # pkg-config output is meant to word-split.
    # shellcheck disable=SC2046
    cc -W -Wall -Werror $(pkg-config --cflags sane-backends) \
       -o "$BIN" "$HERE/test-fd-leak.c" $(pkg-config --libs sane-backends)
fi

if [ $# -gt 0 ]; then
    BACKENDS="$*"
else
    BACKENDS=$(
        {
            grep -vE '^[[:space:]]*(#|$)' "$CONF/dll.conf" || true
            cat "$CONF"/dll.d/* 2>/dev/null || true
        } | grep -vE '^[[:space:]]*(#|$)' | sort -u
    )
fi

field() {   # field <line> <name>  ->  value of name=<n> in line
    printf '%s\n' "$1" | sed -E "s/.*$2= *([0-9]+).*/\1/"
}

# Copy the stock configs so the backend finds its own .conf, then replace
# dll.conf with just that backend. dll.d is not copied, so nothing else is
# loaded.
run_one() {
    b=$1
    d="$WORK/$b"
    mkdir -p "$d"
    cp "$CONF"/*.conf "$d"/ 2>/dev/null || true
    echo "$b" > "$d/dll.conf"

    rc=0
    SANE_CONFIG_DIR="$d" timeout 60 "$BIN" 3 > "$d/out" 2>/dev/null || rc=$?

    case $rc in
    0) ;;
    1)
        first=$(awk '$1 == "start"' "$d/out")
        last=$(awk '$1 == "after" && $2 == "sane_exit"' "$d/out" | tail -1)
        dp=$(( $(field "$last" pipes) - $(field "$first" pipes) ))
        ds=$(( $(field "$last" sockets) - $(field "$first" sockets) ))
        echo "LEAK $b: +$dp pipes, +$ds sockets over 3 cycles"
        ;;
    *)
        echo "FAIL $b: exit status $rc"
        ;;
    esac > "$d/result"
}

n=0
for b in $BACKENDS; do
    run_one "$b" &
    n=$((n + 1))
    if [ $((n % JOBS)) -eq 0 ]; then
        wait
    fi
done
wait

cat "$WORK"/*/result 2>/dev/null | sort
