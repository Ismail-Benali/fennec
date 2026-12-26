#!/bin/sh
# Fennec test runner (POSIX). Compiles every tests/cases/*.fnc, compiles the
# generated C, runs it and compares stdout with the matching .expected file.
set -u

root=$(cd "$(dirname "$0")" && pwd)
proj=$(dirname "$root")
fennec="$proj/fennec"
build="$root/build"

if [ ! -x "$fennec" ]; then
    echo "fennec not found; building the compiler..."
    ( cd "$proj" && gcc -std=c11 -O2 -Wall \
        fennec_lexer.c fennec_parser.c fennec_semantic.c fennec_codegen.c fennec_compiler.c \
        -o fennec -lm ) || { echo "compiler build failed"; exit 1; }
fi

rm -rf "$build"
mkdir -p "$build"

pass=0
fail=0

for src in "$root"/cases/*.fnc; do
    name=$(basename "$src" .fnc)
    cfile="$build/$name.c"
    exe="$build/$name"
    expected="$root/cases/$name.expected"

    if ! "$fennec" "$src" "$cfile" >/dev/null 2>"$build/fennec.err"; then
        echo "FAIL $name (fennec): $(cat "$build/fennec.err")"
        fail=$((fail + 1))
        continue
    fi

    if ! gcc -std=c11 -Wall -Wextra "$cfile" -o "$exe" -lm 2>"$build/gcc.err"; then
        echo "FAIL $name (gcc): $(cat "$build/gcc.err")"
        fail=$((fail + 1))
        continue
    fi
    if [ -s "$build/gcc.err" ]; then
        echo "FAIL $name (gcc warnings): $(cat "$build/gcc.err")"
        fail=$((fail + 1))
        continue
    fi

    "$exe" >"$build/actual.txt" 2>&1
    if diff -q "$expected" "$build/actual.txt" >/dev/null 2>&1; then
        echo "ok   $name"
        pass=$((pass + 1))
    else
        echo "FAIL $name (output mismatch)"
        diff "$expected" "$build/actual.txt" || true
        fail=$((fail + 1))
    fi
done

if [ -d "$root/compile_ok" ]; then
    mkdir -p "$build/compile_ok"
    for src in "$root"/compile_ok/*.fnc; do
        [ -f "$src" ] || continue
        name=$(basename "$src" .fnc)
        cfile="$build/compile_ok/$name.c"
        obj="$build/compile_ok/$name.o"
        if ! "$fennec" "$src" "$cfile" >/dev/null 2>"$build/compile_ok/fennec.err"; then
            echo "FAIL ok_$name (fennec): $(cat "$build/compile_ok/fennec.err")"
            fail=$((fail + 1))
            continue
        fi
        if ! gcc -std=c11 -Wall -Wextra -Werror -c "$cfile" -o "$obj" 2>"$build/compile_ok/gcc.err"; then
            echo "FAIL ok_$name (gcc): $(cat "$build/compile_ok/gcc.err")"
            fail=$((fail + 1))
            continue
        fi
        if [ -s "$build/compile_ok/gcc.err" ]; then
            echo "FAIL ok_$name (gcc warnings): $(cat "$build/compile_ok/gcc.err")"
            fail=$((fail + 1))
            continue
        fi
        echo "ok   ok_$name"
        pass=$((pass + 1))
    done
fi

echo ""
echo "$pass passed, $fail failed"
[ "$fail" -eq 0 ]
