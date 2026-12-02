#!/usr/bin/env bash
# The workflow's test step (.github/workflows/ci.yml): CTest over build/, each test at most
# 5 minutes (CTest's default is 25), with its time and output. When a test fails, the failed
# tests run again on their own through annotate.sh, so the annotations end with their output
# rather than with the list of every test. MECH2_SKIP_TESTS, when set, is a regular expression
# of tests not to run (CTest's -E).
set -u
here="$(cd "$(dirname "$0")" && pwd)"
skip=()
if [ -n "${MECH2_SKIP_TESTS:-}" ]; then
	skip=(-E "$MECH2_SKIP_TESTS")
fi
if ctest --test-dir build --output-on-failure --timeout 300 ${skip[@]+"${skip[@]}"}; then
	exit 0
fi
if "$here/annotate.sh" ctest --test-dir build --rerun-failed --output-on-failure --timeout 300; then
	echo "::error::a test failed, then passed when run again"
fi
exit 1
