#!/bin/sh
# Structure reward vision test: runs the reward_vision movement bench scenario,
# and checks its "rewardvision:" lines and every object's tile coverage.
#
# usage: rewardvision.sh <warzone2100 binary>
# Environment: OUT (default /tmp/gamestate-forkcrc), RUN_TIMEOUT (default 300 seconds).
# Exit status: 0 passed, 1 a check failed, 2 the run failed.
set -u
BIN=${1:?binary}
OUT=${OUT:-/tmp/gamestate-forkcrc}
RUN_TIMEOUT=${RUN_TIMEOUT:-300}
CFG="$OUT/config"
LOG="$OUT/rewardvision.log"
mkdir -p "$CFG"

timeout "$RUN_TIMEOUT" "$BIN" --configdir="$CFG" --movementbench=reward_vision --gamestate-test-seed=1 \
	--gamestate-check-coverage=1 > "$LOG" 2>&1 \
	|| { echo "rewardvision: RUN FAILED (see $LOG)"; exit 2; }

OK=$(grep -c 'rewardvision: [a-z-]*: ok' "$LOG")
BUGS=$(grep -c 'rewardvision: [a-z-]*: BUG' "$LOG")
COVERAGE=$(grep -c 'coverage check (' "$LOG")
echo "rewardvision: $OK ok, $BUGS BUG, $COVERAGE coverage check(s) with a difference (log: $LOG)"
grep 'rewardvision: [a-z-]*: BUG' "$LOG" | sed 's/^.*rewardvision: /  /'
grep 'coverage check (' "$LOG" | head -1 | sed 's/^.*GameState harness: /  /'
# rewarded, seen
[ "$OK" -eq 2 ] && [ "$BUGS" -eq 0 ] && [ "$COVERAGE" -eq 0 ] || exit 1
exit 0
