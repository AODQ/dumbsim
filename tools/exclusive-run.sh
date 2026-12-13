#!/usr/bin/env bash
# runs a command while holding the repo-wide lock for tests and simulations,
#   so only one agent runs either at a time, across every worktree
#
#   tools/exclusive-run.sh build/debug/crime-sim-tests -tc="police*"
#
# waits for whoever holds the lock to finish, and says who that is

set -euo pipefail

if [ "$#" -eq 0 ]; then
	echo "usage: tools/exclusive-run.sh <command> [args...]" >&2
	exit 2
fi

# -- the lock lives in the shared .git directory, seen by every worktree
common="$(git rev-parse --path-format=absolute --git-common-dir)"
lock="$common/exclusive-run.lock"
holder="$common/exclusive-run.holder"

exec 9>"$lock"
if ! flock -n 9; then
	echo "exclusive-run: waiting for $(cat "$holder" 2>/dev/null || echo '?')" >&2
	flock 9
fi
echo "pid $$ in $(pwd) since $(date +%T): $*" >"$holder"
trap 'rm -f "$holder"' EXIT

# -- and gently, so the machine stays usable
nice -n 10 "$@"
