#!/usr/bin/env bash
# Install a self-hosted GitHub Actions runner for the packages workflow's Windows job
# (.github/workflows/packages.yml, docs/packaging.md) on a Linux x86-64 machine. The job
# cross-builds the Windows package with llvm-mingw and tests it under Wine.
#
# Run on that machine, as the user the runner should run as (not root):
#
#   RUNNER_TOKEN=<token> tools/ci/setup_runner.sh [repo_url]
#
#   repo_url        default https://github.com/Kephael/Mechwarrior2-3dRage-Open
#   RUNNER_TOKEN    registration token: GitHub > the repo > Settings > Actions > Runners >
#                   New self-hosted runner (the value after --token; it expires after an
#                   hour and is only good for registering)
#   MECH2_CI_HOME   where the runner goes (default ~/mech2-ci/actions-runner; its _work/
#                   holds the checkouts and, in _work/_tool, the llvm-mingw the job fetches)
#   RUNNER_NAME     default "<hostname>-mech2"
#
# The runner gets the labels self-hosted, Linux, X64 and mech2; the job asks for all four.
# It runs as a systemd user service (mech2-runner.service) with lingering on, so it starts
# at boot without anyone logged in and needs no sudo. Another runner on the same machine
# (another repository's, in its own folder and service) is left alone.
#
#   systemctl --user status mech2-runner     journalctl --user -u mech2-runner
set -euo pipefail

REPO_URL="${1:-https://github.com/Kephael/Mechwarrior2-3dRage-Open}"
CI_HOME="${MECH2_CI_HOME:-$HOME/mech2-ci}"
RUNNER_DIR="$CI_HOME/actions-runner"
NAME="${RUNNER_NAME:-$(hostname -s)-mech2}"
SERVICE=mech2-runner.service

if [ "$(id -u)" = "0" ]; then
	echo "ERROR: run as the (non-root) user the runner should run as." >&2
	exit 1
fi
if [ "$(uname -s)" != "Linux" ] || [ "$(uname -m)" != "x86_64" ]; then
	echo "ERROR: needs Linux x86-64 (llvm-mingw's Linux release, Wine)." >&2
	exit 1
fi
for cmd in curl tar python3; do
	command -v "$cmd" >/dev/null 2>&1 || { echo "ERROR: missing $cmd" >&2; exit 1; }
done
if [ -z "${RUNNER_TOKEN:-}" ]; then
	echo "ERROR: set RUNNER_TOKEN (GitHub > Settings > Actions > Runners > New self-hosted runner)." >&2
	exit 1
fi

# What the job needs. The token lasts an hour, so a missing tool is reported, not fatal:
# the runner registers now and the job fails at its first step until the packages are in.
missing=()
for cmd in git cmake ninja pkg-config bsdtar glslc wine xvfb-run xauth unzip; do
	command -v "$cmd" >/dev/null 2>&1 || missing+=("$cmd")
done
if [ ${#missing[@]} -gt 0 ]; then
	echo "WARNING: the job will need: ${missing[*]}" >&2
	echo "  Debian/Ubuntu: sudo apt-get update && sudo apt-get install -y --no-install-recommends git cmake ninja-build pkgconf libarchive-tools glslc wine xvfb xauth unzip" >&2
	echo "  Arch:          sudo pacman -S --needed git cmake ninja pkgconf libarchive shaderc wine xorg-server-xvfb xorg-xauth unzip" >&2
fi

mkdir -p "$RUNNER_DIR"
cd "$RUNNER_DIR"

if [ ! -x ./config.sh ]; then
	release="$(curl -fsSL https://api.github.com/repos/actions/runner/releases/latest)"
	read -r version sha < <(python3 -c '
import json, re, sys
r = json.load(sys.stdin)
v = r["tag_name"].lstrip("v")
m = re.search(r"<!-- BEGIN SHA linux-x64 -->([0-9a-f]{64})<!-- END SHA linux-x64 -->", r.get("body") or "")
print(v, m.group(1) if m else "")' <<<"$release")
	if [ -z "$sha" ]; then
		echo "ERROR: the runner release $version lists no SHA-256 for linux-x64" >&2
		exit 1
	fi
	archive="actions-runner-linux-x64-${version}.tar.gz"
	echo "== Downloading GitHub Actions runner $version"
	curl -fsSL -o "$archive" "https://github.com/actions/runner/releases/download/v${version}/${archive}"
	echo "$sha  $archive" | sha256sum -c -
	tar -xzf "$archive"
	rm -f "$archive"
fi

# Environment for every job this runner runs (read by the runner at start).
cat >.env <<EOF
LANG=C.UTF-8
EOF

if [ -f .runner ]; then
	echo "== Runner already configured here; replacing its registration"
fi
./config.sh --unattended --replace \
	--url "$REPO_URL" --token "$RUNNER_TOKEN" \
	--name "$NAME" --labels mech2 --work _work

echo "== Installing the runner as a systemd user service ($SERVICE)"
if loginctl enable-linger "$(id -un)" 2>/dev/null && [ "$(loginctl show-user "$(id -un)" -p Linger --value 2>/dev/null)" = "yes" ]; then
	mkdir -p "$HOME/.config/systemd/user"
	cat >"$HOME/.config/systemd/user/$SERVICE" <<UNIT
[Unit]
Description=GitHub Actions runner for mech2's packages workflow ($RUNNER_DIR)
After=network-online.target
Wants=network-online.target

[Service]
WorkingDirectory=$RUNNER_DIR
ExecStart=$RUNNER_DIR/run.sh
Restart=always
RestartSec=10
KillSignal=SIGTERM
TimeoutStopSec=5min

[Install]
WantedBy=default.target
UNIT
	systemctl --user daemon-reload
	systemctl --user enable "$SERVICE"
	systemctl --user restart "$SERVICE"
	sleep 5
	systemctl --user --no-pager status "$SERVICE" | head -n 5 || true
else
	echo "No lingering here: start the runner by hand with $RUNNER_DIR/run.sh, or have an admin run 'sudo ./svc.sh install $(id -un)' in $RUNNER_DIR."
fi

echo "== Done: runner '$NAME' (labels: self-hosted, Linux, X64, mech2) for $REPO_URL"
