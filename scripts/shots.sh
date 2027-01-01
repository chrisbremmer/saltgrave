#!/usr/bin/env bash
# One command from source to a set of screenshots of the whole game.
#
#   scripts/shots.sh [label]     -> shots/<label>/NN-name.png, sheet-N.png, index.txt
#   scripts/shots.sh --motion [label]
#                                -> shots/<label>/motion-<move>.png: eight frames of each move, one every
#                                   few ticks (the step is printed on each tile and in index.txt), and
#                                   motion-<move>-contact.png: twelve consecutive ticks around the tick
#                                   an attack lands (that tile has a red bar). index.txt says when no clean
#                                   instance of a move came and what is wrong with the one shown
#   scripts/shots.sh --validate [label]
#                                -> the stills run with the RDP validator on; prints each distinct
#                                   validator message and how often it appeared. Messages from
#                                   stretches the validator read twice are counted apart: they do
#                                   not describe what was drawn (tools/validator_report.py)
#   scripts/shots.sh --compare before after
#                                -> shots/before-vs-after/compare-N.png
#
# Builds the SHOTS=1 ROM, runs it in ares until it reports that it is done,
# stops that ares, and decodes the frames it wrote to its log. The run is the
# same every time (fixed seed, one tick per frame), so two labels can be
# compared picture by picture. Takes about two minutes.
set -euo pipefail
source "$(dirname "$0")/env.sh"

if [[ "${1:-}" == "--compare" ]]; then
  exec python3 "$ROOT/tools/shots.py" --compare "$ROOT/shots/$2" "$ROOT/shots/$3" "$ROOT/shots/$2-vs-$3"
fi

MODE=1; ROM=saltgrave-shots; VALIDATE=0
if [[ "${1:-}" == "--motion" ]]; then MODE=2; ROM=saltgrave-motion; shift; fi
if [[ "${1:-}" == "--validate" ]]; then VALIDATE=1; ROM="$ROM-validate"; shift; fi
LABEL="${1:-latest}"
LOG="$ROOT/emu/shots.log"
"$ROOT/build.sh" SHOTS=$MODE VALIDATE=$VALIDATE >/dev/null
mkdir -p "$ROOT/emu"; rm -f "$LOG"

"$ROOT/scripts/run-ares.sh" --mute --log "$LOG" "$ROOT/$ROM.z64" &
PID=$!
trap 'kill "$PID" 2>/dev/null || true' EXIT

for ((i = 0; i < 600; i++)); do      # up to 20 minutes on a busy machine
  grep -q "^SHOTS done" "$LOG" 2>/dev/null && break
  kill -0 "$PID" 2>/dev/null || { echo "ares exited before the run finished; see $LOG" >&2; exit 1; }
  sleep 2
done
grep -q "^SHOTS done" "$LOG" || { echo "timed out waiting for the run; see $LOG" >&2; exit 1; }
kill "$PID" 2>/dev/null || true

python3 "$ROOT/tools/shots.py" "$LOG" "$ROOT/shots/$LABEL"
if [[ $VALIDATE == 1 ]]; then
  python3 "$ROOT/tools/validator_report.py" "$LOG" || true
fi
