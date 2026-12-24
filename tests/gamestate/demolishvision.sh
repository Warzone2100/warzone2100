#!/bin/sh
# Half-demolished structures test: runs the demolish_vision movement bench scenario,
# and checks its "demolishvision:" lines and every object's tile coverage.
#
# usage: demolishvision.sh <warzone2100 binary>
# Environment: OUT (default /tmp/gamestate-forkcrc), RUN_TIMEOUT (default 300 seconds).
# Exit status: 0 passed, 1 a check failed, 2 the run failed.
set -u
BIN=${1:?binary}
OUT=${OUT:-/tmp/gamestate-forkcrc}
RUN_TIMEOUT=${RUN_TIMEOUT:-300}
CFG="$OUT/config"
LOG="$OUT/demolishvision.log"
mkdir -p "$CFG"

timeout "$RUN_TIMEOUT" "$BIN" --configdir="$CFG" --movementbench=demolish_vision --gamestate-test-seed=1 \
	--gamestate-check-coverage=1 > "$LOG" 2>&1 \
	|| { echo "demolishvision: RUN FAILED (see $LOG)"; exit 2; }

OK=$(grep -c 'demolishvision: [a-z-]*: ok' "$LOG")
BUGS=$(grep -c 'demolishvision: [a-z-]*: BUG' "$LOG")
COVERAGE=$(grep -c 'coverage check (' "$LOG")
echo "demolishvision: $OK ok, $BUGS BUG, $COVERAGE coverage check(s) with a difference (log: $LOG)"
grep 'demolishvision: [a-z-]*: BUG' "$LOG" | sed 's/^.*demolishvision: /  /'
grep 'coverage check (' "$LOG" | head -1 | sed 's/^.*GameState harness: /  /'
# jammed, unjammed, rejammed
[ "$OK" -eq 3 ] && [ "$BUGS" -eq 0 ] && [ "$COVERAGE" -eq 0 ] || exit 1
exit 0
