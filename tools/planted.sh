#!/bin/sh
# Planted-bug check: apply one deliberate bug at a time to a copy of the
# sources, rebuild, and confirm the conformance suite (or the GC stress run)
# catches it. Exits non-zero if any planted bug goes unnoticed.
# usage: sh tools/planted.sh [scratch-dir]
set -u
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
work=${1:-${TMPDIR:-/tmp}/marlinspike-planted}
CC=${CC:-cc}
missed=0

plant() { # name file perl-substitution [engine flags]
    name=$1 file=$2 subst=$3
    shift 3
    rm -rf "$work"
    mkdir -p "$work"
    cp -R "$root/src" "$work/src"
    if ! perl -0pi -e "\$n = ($subst); END { exit(\$n ? 0 : 1) }" "$work/src/$file"; then
        echo "planted bug '$name': pattern not found in $file"
        missed=$((missed + 1))
        return
    fi
    (cd "$work" && for c in src/*.c; do $CC -std=c11 -D_POSIX_C_SOURCE=200809L -O1 -ffp-contract=off -fno-strict-aliasing -c "$c" -o "${c%.c}.o" || exit 1; done && $CC -o ms src/*.o -lm) > "$work/build.log" 2>&1 || {
        echo "planted bug '$name': build failed"; missed=$((missed + 1)); return; }
    if sh "$root/tests/run.sh" "$work/ms" "$@" > "$work/test.log" 2>&1; then
        echo "MISSED  $name"
        missed=$((missed + 1))
    else
        echo "caught  $name ($(grep -c '^FAIL' "$work/test.log") failing test files)"
    fi
}

plant "ASI: postfix ++ allowed after a line break" parse_expr.c 's/\(t->punct == P_INC \|\| t->punct == P_DEC\) && !t->nl\)/(t->punct == P_INC || t->punct == P_DEC))/'
plant "IC: prototype changes do not invalidate caches" object.c 's/if \(o->isproto\) vm->proto_epoch\+\+;/(void)o;/'
plant "GC: native root stack is not marked" gc.c 's/for \(int i = 0; i < vm->nroots; i\+\+\)/for (int i = 0; i < 0; i++)/' --gc-stress
plant "Format: -0 prints as 0" inspect.c 's/if \(d == 0 && 1 \/ d < 0\) buf_puts\(&b, "-0"\);/if (0) {}/'
plant "Format: exponent threshold 20 instead of 21" numconv.c 's/if \(n <= k && k <= 21\)/if (n <= k \&\& k < 21)/'
plant "Sort: equal elements swap (unstable)" builtins_array.c 's/return !\(d < 0\);/return d > 0;/'
plant "TDZ: let read before initialisation is allowed" interp.c 's/if \(RA == V_HOLE\) \{\n                err_name\(vm, E_REFERENCE, "Cannot access/if (0) {\n                err_name(vm, E_REFERENCE, "Cannot access/'
plant "Equality: null == 0 is true" ops.c 's/if \(v_isnullish\(a\) \|\| v_isnullish\(b\)\) return 0;/if (v_isnullish(a) || v_isnullish(b)) return a == V_NULL \&\& v_isnum(b) \&\& v_num(b) == 0;/'
rm -rf "$work"
echo "planted bugs missed: $missed"
[ "$missed" -eq 0 ]
