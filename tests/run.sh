#!/bin/sh
# Conformance suite: run every tests/conformance/*.js and compare its output
# with the checked-in .expected file (generated once from Node).
# A test with a NAME.status file ends in an uncaught error: its stdout must
# match NAME.expected (Node's stdout), its exit status NAME.status (Node's),
# and its stderr NAME.stderr (the engine's own wording, which differs from
# Node's stack traces). Every other test must exit 0 with stdout and stderr
# together equal to NAME.expected.
# usage: sh tests/run.sh BINARY [extra engine flags...]
set -u
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
bin=${1:?usage: run.sh BINARY [flags]}
shift
case $bin in /*) ;; *) bin=$(pwd)/$bin ;; esac
pass=0
fail=0
tmp=${TMPDIR:-/tmp}/marlinspike-conf.$$
for t in "$here"/conformance/*.js; do
    name=$(basename "$t" .js)
    base=$here/conformance/$name
    ok=1
    if [ -f "$base.status" ]; then
        "$bin" "$@" "$t" > "$tmp" 2> "$tmp.err"
        status=$?
        cmp -s "$tmp" "$base.expected" || ok=0
        cmp -s "$tmp.err" "$base.stderr" || ok=0
        [ "$status" -eq "$(cat "$base.status")" ] || ok=0
    else
        "$bin" "$@" "$t" > "$tmp" 2>&1
        status=$?
        cmp -s "$tmp" "$base.expected" || ok=0
        [ "$status" -eq 0 ] || ok=0
    fi
    if [ "$ok" -eq 1 ]; then
        pass=$((pass + 1))
    else
        fail=$((fail + 1))
        echo "FAIL $name (exit status $status)"
        diff "$tmp" "$base.expected" | head -20
        [ -f "$base.stderr" ] && diff "$tmp.err" "$base.stderr" | head -10
    fi
done
rm -f "$tmp" "$tmp.err"
echo "conformance: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
