#!/usr/bin/env bash
# Prints the release notes for one version: its section from CHANGELOG.md plus download tips.
# Usage: scripts/release-notes.sh v0.9.0
set -euo pipefail
version="$1"
section=$(awk -v v="## $version" '
  $0 == v { on = 1; next }
  on && /^## / { exit }
  on { print }
' CHANGELOG.md)
if [ -z "$(echo "$section" | tr -d '[:space:]')" ]; then
  echo "CHANGELOG.md has no section '## $version'. Add one before releasing." >&2
  exit 1
fi
echo "$section" | sed -e '/./,$!d'   # drop leading blank lines
cat <<'TIPS'

---

**How to run it:** download `ParametricCAD.exe` below and double-click it. Nothing to install.
If Windows SmartScreen warns, click **More info → Run anyway** (the exe isn't signed).
Camera: right drag = orbit, middle drag = pan, wheel = zoom.
TIPS
