#!/usr/bin/env bash
# Runs a command in a workflow step (.github/workflows/ci.yml) with its output shown as
# usual. When it fails, its error and warning lines and its last lines are repeated as error
# annotations: GitHub shows those on the run's page and on a pull request, and its API gives
# them to anyone, where a job's log needs a sign-in.
#
#   tools/ci/annotate.sh <command> [arguments]
#
# Runs under the bash of every job: Linux's, MSYS2's and macOS's 3.2.
set -u
log="$(mktemp "${RUNNER_TEMP:-/tmp}/annotate.XXXXXX")"
"$@" 2>&1 | tee "$log"
status=${PIPESTATUS[0]}
if [ "$status" -ne 0 ]; then
	# A workflow command's text is one line: %, CR and LF are escaped, and a property's
	# value (the title) escapes : and , as well.
	encode() {
		tr -d '\r' | cut -c1-1000 | sed -e 's/%/%25/g' | awk '{ printf "%s%%0A", $0 }'
	}
	title="$(printf '%s' "$*" | cut -c1-120 | sed -e 's/%/%25/g' -e 's/:/%3A/g' -e 's/,/%2C/g')"
	# Compiler and linker errors and warnings, failed tests and the like, first 60; then the
	# output's end. A line keeps its first 1000 characters, enough for a link command.
	errors="$(grep -i -E 'error|warning|fail|abort|assert|exception|timeout|not found|segmentation|ignoring' "$log" | head -n 60 | encode)"
	if [ -n "$errors" ]; then
		echo "::error title=${title} (errors and warnings)::${errors}"
	fi
	echo "::error title=${title} (last lines; exit ${status})::$(tail -n 60 "$log" | encode)"
fi
rm -f "$log"
exit "$status"
