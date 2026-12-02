#!/usr/bin/env bash
#
# mayhem/test.sh — known-answer functional test of the vendored Spine runtimes (3.8 and 4.2),
# built by mayhem/build.sh with normal flags. Each self-test parses a committed atlas and
# skeleton (mayhem/testdata/), poses the skeleton through two animations, and prints regions,
# structure and bone world transforms; the output must match the golden file exactly.
# Does not compile anything.
set -uo pipefail
[ -n "${SOURCE_DATE_EPOCH:-}" ] || unset SOURCE_DATE_EPOCH
SRC="${SRC:-/mayhem}"
cd "$SRC"

emit_ctrf() {
  local tool="$1" passed="$2" failed="$3" skipped="${4:-0}" pending="${5:-0}" other="${6:-0}"
  local tests=$(( passed + failed + skipped + pending + other ))
  cat > "${CTRF_REPORT:-$SRC/ctrf-report.json}" <<JSON
{
  "results": {
    "tool": { "name": "$tool" },
    "summary": {
      "tests": $tests,
      "passed": $passed,
      "failed": $failed,
      "pending": $pending,
      "skipped": $skipped,
      "other": $other
    }
  }
}
JSON
  printf 'CTRF {"results":{"tool":{"name":"%s"},"summary":{"tests":%d,"passed":%d,"failed":%d,"pending":%d,"skipped":%d,"other":%d}}}\n' \
    "$tool" "$tests" "$passed" "$failed" "$pending" "$skipped" "$other"
  [ "$failed" -eq 0 ]
}

T="$SRC/mayhem/testdata"
passed=0; failed=0
for v in 38 42; do
  bin="$SRC/mayhem/out/spine${v}_selftest"
  if [ ! -x "$bin" ]; then
    echo "FAIL spine$v: $bin missing (mayhem/build.sh should have built it)"; failed=$((failed+1)); continue
  fi
  out="$("$bin" "$T/fixture.atlas" "$T/skeleton$v.json" 2>&1)"
  if diff -u "$T/expected$v.txt" <(printf '%s\n' "$out"); then
    echo "PASS spine$v"; passed=$((passed+1))
  else
    echo "FAIL spine$v: output differs from $T/expected$v.txt"; failed=$((failed+1))
  fi
done
emit_ctrf "spine-known-answer" "$passed" "$failed"
