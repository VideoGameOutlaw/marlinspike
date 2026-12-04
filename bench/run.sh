#!/bin/sh
# Time each kernel with Marlinspike and with `node --jitless` (best of 3 runs,
# wall clock) and check that both print the same result.
# usage: sh bench/run.sh BINARY
set -u
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
bin=${1:?usage: run.sh BINARY}
case $bin in /*) ;; *) bin=$(pwd)/$bin ;; esac
best() { # command... -> prints best wall time in ms (no shell in between)
    perl -MTime::HiRes=time -e '
        open(STDOUT, ">", "/dev/null"); open(STDERR, ">", "/dev/null");
        my $best = 1e9;
        for (1..3) { my $t = time; system { $ARGV[0] } @ARGV; my $d = (time - $t) * 1000; $best = $d if $d < $best; }
        open(my $fd, ">&=", 3) or die; printf $fd "%.0f\n", $best;' "$@" 3>&1
}
printf '%-14s %12s %16s %8s\n' kernel "marlinspike" "node --jitless" ratio
for f in "$here"/*.js; do
    name=$(basename "$f" .js)
    a=$("$bin" "$f")
    b=$(node --jitless "$f" 2>/dev/null)
    [ "$a" = "$b" ] || { echo "$name: outputs differ"; continue; }
    tm=$(best "$bin" "$f")
    tn=$(best node --jitless "$f")
    ratio=$(perl -e "printf '%.2f', $tm / $tn")
    printf '%-14s %10s ms %13s ms %7sx\n' "$name" "$tm" "$tn" "$ratio"
done
