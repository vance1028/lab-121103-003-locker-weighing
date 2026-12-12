#!/bin/sh
# SPDX-License-Identifier: MIT
# Offline reconciliation tool — protocol-level test harness.
# Exercises both fixture scenarios against both self-built ELFs, checks
# determinism, exit-code parity, evidence outputs and the resource budget.
set -eu

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TOOL="$ROOT/tool/build/offline-recon"
SAMPLES="$ROOT/samples"
BUILD="$ROOT/build"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

fail=0
check() {
    # check <description> <expected-exit> <actual-exit>
    if [ "$2" != "$3" ]; then
        echo "FAIL: $1 (expected exit $2, got $3)"
        fail=1
    else
        echo "ok:   $1"
    fi
}
grepq() { grep -q "$2" "$1" || { echo "FAIL: $3"; fail=1; }; }

# --- build the endpoints if needed -----------------------------------------
if [ ! -x "$BUILD/endpoint-v1" ] || [ ! -x "$BUILD/endpoint-v2" ]; then
    (cd "$ROOT" && sh run.sh build >/dev/null)
fi

# --- scenario runs are deterministic and exit 0 ----------------------------
for sc in normal boundary; do
    "$TOOL" reconcile --samples "$SAMPLES" --scenario "$sc" \
        --elf1 "$BUILD/endpoint-v1" --elf2 "$BUILD/endpoint-v2" \
        --out "$TMP/$sc.a"
    rc=$?
    check "$sc reconcile exit 0" 0 "$rc"
    "$TOOL" reconcile --samples "$SAMPLES" --scenario "$sc" \
        --elf1 "$BUILD/endpoint-v1" --elf2 "$BUILD/endpoint-v2" \
        --out "$TMP/$sc.b"
    if diff -u "$TMP/$sc.a" "$TMP/$sc.b" >/dev/null; then
        echo "ok:   $sc output deterministic across runs"
    else
        echo "FAIL: $sc non-deterministic output"; fail=1
    fi
done

# --- firmware parity: both ELFs and the in-process model agree -------------
for sc in normal boundary; do
    grepq "$TMP/$sc.a" "builds_agree_stdout=yes" "$sc firmware stdout parity"
    grepq "$TMP/$sc.a" "builds_agree_exit=yes" "$sc firmware exit parity"
    grepq "$TMP/$sc.a" "model_matches_v1=yes" "$sc model matches v1"
    grepq "$TMP/$sc.a" "model_matches_v2=yes" "$sc model matches v2"
done

# --- direct endpoint exit codes --------------------------------------------
"$BUILD/endpoint-v1" >/dev/null 2>&1 || rc=$?
check "endpoint no-arg exit 2" 2 "${rc:-0}"; unset rc
"$BUILD/endpoint-v1" /nonexistent/path.tsv >/dev/null 2>&1 || rc=$?
check "endpoint missing-file exit nonzero" "true" "$([ "${rc:-0}" != 0 ] && echo true || echo false)"; unset rc

# --- physical evidence guarantees ------------------------------------------
B="$TMP/boundary.a"
grepq "$B" "hypotheses] count=3" "boundary keeps three compatible occupations"
grepq "$B" "not_provable_empty=301,302" "301/302 cannot be proven empty"
grepq "$B" "packet=11 open=1 close=9 barcode_tick=2 verdict=entry" "F11 entry"
grepq "$B" "packet=16 open=27 close=34 barcode_tick=28 verdict=exit" "old-claim exit"
grepq "$B" "packet=13 open=12 close=16 barcode_tick=13 verdict=indeterminate" \
      "temporary lift stays indeterminate"
grepq "$B" "packet=17 open=40 close=46 barcode_tick=42 verdict=entry" "L40 entry"
grepq "$B" "grid=301 actual_change=" "301 weight change traceable"
grepq "$B" "grid=302 actual_change=" "302 weight change traceable"
grepq "$B" "phase-1 channel observed under phase-2 calibration" "late channel flagged"
grepq "$B" "DUP-SHORT-BARCODE" "shared short barcode tracked by serial"
grepq "$B" "external-load,not-a-grid-proof" "front-desk nets never prove a grid"
grepq "$B" "receipt=WPC rev=1 box=boxed-C grid=301+302 kind=claimed-net" \
      "late claimed-net tied to its grid set"
if grep -q "receipt=WP1.*late-correction" "$B"; then
    echo "FAIL: initial front-desk receipt mislabelled late"; fail=1
else
    echo "ok:   only the genuinely late correction is flagged"
fi
# If any cycle genuinely spans epochs it must carry the no-subtraction note.
if grep -q "same_clock=NO" "$B"; then
    grepq "$B" "cycle spans tare epochs" "mixed-epoch subtraction forbidden"
else
    echo "ok:   no cycle mixes tare epochs"
fi

# retare-only packet 14 must not appear as a door cycle
if grep -q "packet=14 open=" "$B"; then
    echo "FAIL: retare packet 14 misreported as door cycle"; fail=1
else
    echo "ok:   retare packet 14 excluded from door cycles"
fi

# --- ledger guarantees ------------------------------------------------------
grepq "$B" "id=E24 kind=attempt-issue decision=deferred" "tick-25 attempt deferred by admin window"
grepq "$B" "id=E22 kind=issue decision=deferred" "tick-23 issue deferred by admin window"
grepq "$B" "id=H21 kind=expire decision=expired" "H21 expires uncollected"
grepq "$B" "id=F11 kind=revision decision=revised" "F11 revision is a correction, not a re-issue"
grepq "$B" "301=released(Q19)" "collected old claim Q19 still queryable/released"
grepq "$B" "302=released(Q14)" "collected old claim Q14 still queryable/released"
grepq "$B" "side-counter=empty-certified" "independent side counter certified empty"
# No composite grid key may leak into final status.
if grep -qE '^\s+[0-9A-Za-z-]+\+[0-9A-Za-z]+=' "$B"; then
    echo "FAIL: composite grid key in final status"; fail=1
else
    echo "ok:   no composite grid keys in final status"
fi

# duplicate redeem of H18 must not create a second grant
if [ "$(grep -c 'id=H18 kind=redeem decision=granted' "$B")" -ne 0 ]; then
    echo "FAIL: duplicate redeem granted a new ticket"; fail=1
else
    echo "ok:   duplicate redeem never grants twice"
fi

# --- normal: no identity evidence means honest not-provable-empty ----------
N="$TMP/normal.a"
grepq "$N" "301=not-provable-empty" "normal 301 honestly unresolved"
grepq "$N" "302=not-provable-empty" "normal 302 honestly unresolved"

# --- resource budget: 6000 contacts, single core, <50s, <128MiB ------------
"$TOOL" stress --contacts 6000 > "$TMP/stress.out"
rc=$?
check "stress exit 0 under budget" 0 "$rc"
cat "$TMP/stress.out"
grepq "$TMP/stress.out" "within_50s=yes" "stress within 50 seconds"
grepq "$TMP/stress.out" "within_128mib=yes" "stress within 128 MiB RSS"
# determinism of the stress content digest across runs (ignore timing/rss)
"$TOOL" stress --contacts 6000 > "$TMP/stress2.out"
norm() { sed -E 's/elapsed_ms=[0-9]+ //; s/peak_rss_kib=[0-9]+ //'; }
if [ "$(norm < "$TMP/stress.out")" = "$(norm < "$TMP/stress2.out")" ]; then
    echo "ok:   stress digest deterministic"
else
    echo "FAIL: stress digest differs"; fail=1
fi

echo
if [ "$fail" -eq 0 ]; then
    echo "ALL TESTS PASSED"
    exit 0
fi
echo "TESTS FAILED"
exit 1
