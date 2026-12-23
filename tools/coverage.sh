#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu

out=$1
gcc=${GCC:-gcc}
gcov=${GCOV:-gcov}
flags="-std=c99 -O0 -g -Iinclude -Isrc -Iport -Itests/unity"

rm -rf "$out"
mkdir -p "$out"

for file in src/*.c; do
  $gcc $flags --coverage -fcondition-coverage -c "$file" -o "$out/$(basename "$file" .c).o"
done
for test in tests/test_*.c; do
  program=$out/$(basename "$test" .c)
  $gcc $flags "$test" tests/unity/unity.c port/*.c "$out"/*.o --coverage -o "$program"
  "$program" >"$program.log" || { cat "$program.log"; exit 1; }
done

for file in src/*.c; do
  $gcov --branch-probabilities --conditions --stdout "$out/$(basename "$file" .c).gcda"
done >"$out/report.txt"
for file in src/*.c; do
  $gcov --no-output --branch-probabilities --conditions "$out/$(basename "$file" .c).gcda"
done >"$out/summary.txt"

awk -F"[:' ]+" '
  /^File/ { file = $2; split("", seen); next }
  /^(Lines executed|Taken at least once|Condition outcomes covered)/ && file ~ /^src\// {
    split($0, part, /[:%]/)
    kind = /^Lines/ ? "lines" : /^Taken/ ? "branches" : "mc/dc"
    if (seen[kind]++) next
    printf "%-22s %-9s %s\n", file, kind, substr($0, index($0, ":") + 1)
    if (part[2] + 0 < 100) missing = 1
    measured[kind] = 1
  }
  END {
    if (!measured["lines"] || !measured["branches"] || !measured["mc/dc"]) { print "coverage was not measured"; exit 1 }
    if (missing) { print "NOT FULLY COVERED"; exit 1 }
    print "100% line, branch and MC/DC coverage"
  }' "$out/summary.txt" || {
  grep -nE '#####|condition .* not covered|branch .*(taken 0%|never executed)' "$out/report.txt" || true
  exit 1
}
