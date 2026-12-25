#!/bin/sh
# Usage: lean_check.sh [project_dir]   (default: ../doc-audio-engine/proofs, a sibling repository; the Mathlib project is proofs_real)
# Builds the Lean project and fails on: a build error, any `sorry`, or any axiom outside the
# allowed set. Every source file is elaborated again (lake env lean) so that `#print axioms`
# is read from fresh output even when `lake build` is fully cached; zero axiom lines is a failure.
# Exit 77 (ctest SKIPPED) when `lake` is not installed. Models only: see doc-audio-engine manual chapter 07.
set -u
here=$(cd "$(dirname "$0")/.." && pwd)
proj=${1:-$here/../doc-audio-engine/proofs}
command -v lake >/dev/null 2>&1 || { echo "SKIP: lake not found"; exit 77; }
[ -d "$proj" ] || { echo "FAIL: Lean project not found at $proj (doc-audio-engine missing? pass its proofs path)"; exit 2; }
cd "$proj" || exit 2
out=$(mktemp) || exit 2
trap 'rm -f "$out"' EXIT
lake build >"$out" 2>&1; rc=$?
cat "$out"
[ $rc -eq 0 ] || { echo "FAIL: lake build rc=$rc"; exit 1; }
files=$(find . -name '*.lean' -not -path './.lake/*' -not -name 'lakefile.lean' | sort)
if grep -nw 'sorry' $files | grep -v '^[^:]*:[0-9]*:[[:space:]]*--' | grep -v '/-!' >/dev/null; then
  echo "FAIL: sorry found"; grep -nw 'sorry' $files; exit 1
fi
if grep -nwE 'native_decide|bv_decide' $files | grep -v '^[^:]*:[0-9]*:[[:space:]]*--' >/dev/null; then
  echo "FAIL: native_decide/bv_decide found"; exit 1
fi
: >"$out"
for f in $files; do lake env lean "$f" >>"$out" 2>&1 || { echo "FAIL: $f does not elaborate"; tail -5 "$out"; exit 1; }; done
if grep -q "declaration uses 'sorry'" "$out"; then echo "FAIL: build reports sorry"; exit 1; fi
bad=$(grep -o "depends on axioms: \[[^]]*\]" "$out" | tr -d '[]' | sed 's/depends on axioms: //' | tr ',' '\n' | sed 's/^ *//;s/ *$//' | grep -v '^$' | grep -vx -e propext -e Classical.choice -e Quot.sound)
if [ -n "$bad" ]; then echo "FAIL: axioms outside the allowed set:"; echo "$bad"; exit 1; fi
n=$(grep -c "does not depend on any axioms\|depends on axioms" "$out")
[ "$n" -gt 0 ] || { echo "FAIL: no #print axioms line seen (every theorem file must print its axioms)"; exit 1; }
echo "lean_check ok: build passed, no sorry, axioms within {propext, Classical.choice, Quot.sound}, $n #print axioms lines seen"
