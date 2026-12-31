#!/usr/bin/env bash
# Launch the ROM in ares using a project-local settings file, so the user's own
# ares configuration is never modified.
#
#   scripts/run-ares.sh [--4mb] [--mute] [--log FILE] [rom.z64]
#
# Homebrew mode is always on (it enables the ISViewer debug channel the game
# logs to). --4mb removes the Expansion Pak to test the 4 MB baseline.
set -euo pipefail
source "$(dirname "$0")/env.sh"

EXPANSION=true; MUTE=false; LOG=""; ROM="$ROOT/$ROM_NAME.z64"
while (( $# )); do
  case "$1" in
    --4mb)  EXPANSION=false; shift ;;
    --mute) MUTE=true; shift ;;
    --log)  LOG="$2"; shift 2 ;;
    *)      ROM="$1"; shift ;;
  esac
done

EMU="$ROOT/emu"
SETTINGS="$EMU/settings.bml"
mkdir -p "$EMU/saves" "$EMU/screenshots"

# First run: let ares write its defaults, then patch the few values we need.
if [[ ! -f "$SETTINGS" ]]; then
  "$ARES_BIN" --settings-file "$SETTINGS" --dump-all-settings >/dev/null 2>&1 || true
  if [[ ! -f "$SETTINGS" ]]; then
    "$ARES_BIN" --settings-file "$SETTINGS" --no-file-prompt >/dev/null 2>&1 &
    pid=$!; sleep 3; kill "$pid" 2>/dev/null || true; wait "$pid" 2>/dev/null || true
  fi
fi
patch_setting() { # section key value  (two-space indented key under a top-level section)
  /usr/bin/python3 - "$SETTINGS" "$1" "$2" "$3" <<'PY'
import sys
path, section, key, value = sys.argv[1:5]
lines = open(path).read().split("\n")
cur = None
for i, line in enumerate(lines):
    if line and not line.startswith(" "):
        cur = line.split(":")[0]
    elif cur == section and line.startswith("  ") and not line.startswith("   "):
        name = line.strip().split(":")[0]
        if name == key:
            lines[i] = "  %s: %s" % (key, value) if value else "  %s" % key
open(path, "w").write("\n".join(lines))
PY
}
patch_setting Input Defocus Allow          # keep running when not focused
patch_setting General HomebrewMode true
patch_setting General NoFilePrompt true
patch_setting Audio Mute "$MUTE"
patch_setting Nintendo64 ExpansionPak "$EXPANSION"
patch_setting Paths Saves "$EMU/saves/"
patch_setting Paths Screenshots "$EMU/screenshots/"

if [[ -n "$LOG" ]]; then
  exec "$ARES_BIN" --settings-file "$SETTINGS" --system "Nintendo 64" "$ROM" >"$LOG" 2>&1
else
  exec "$ARES_BIN" --settings-file "$SETTINGS" --system "Nintendo 64" "$ROM"
fi
