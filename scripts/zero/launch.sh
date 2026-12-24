#!/bin/bash
# Starts og_zero from M5's launcher (APPLaunch, v0.98.3): the launcher entry
# (scripts/zero/origenesis.desktop) runs this file. run.sh is the same start
# from SSH (for development).
#
# The launcher runs this as its child and waits for it; it keeps running
# meanwhile (stopping it would end this too: its service holds its
# children). og_zero runs as a transient user service, as from run.sh, for
# its real-time priority; og_session.sh asks PipeWire to let go of the card
# before (v0.98.11.4: PipeWire keeps running, as for M5's own apps) and puts
# everything back after, as the service's ExecStopPost, so however og_zero
# ends. The launcher then shows its home screen at once (up to v0.98.11.3
# PipeWire was stopped and the launcher restarted, showing its start screen).
#
# og_zero's output: ~/ORIGENESIS/og_zero.log (this start's; v0.98.11.6: the
# start before keeps its log as og_zero.prev.log, one only). Options given to this
# script go to og_zero (the launcher gives none; for checks from SSH).
#
# How it ends: ESC held on the device (2.5 s). Also:
#   - the launcher ending this script (SIGTERM / SIGKILL to its process
#     group; its own ESC held for 3 s does that, but og_zero has the keys)
#   - og_zero ending by itself (an error, a crash, kill -9)
#   - this script killed, even with SIGKILL: og_zero sees it gone (--exit-with)
#
# store-deb: the Store package installs this file as
# /usr/share/APPLaunch/bin/origenesis-launch (the launcher's bin/ is shared by
# every app, hence the name) and og_session.sh as origenesis-session next to
# it; whichever name is there is used.
DIR=$(cd "$(dirname "$0")" && pwd)
SESSION="$DIR/og_session.sh"
[ -x "$DIR/origenesis-session" ] && SESSION="$DIR/origenesis-session"
DATA=${OG_DATA:-$HOME/ORIGENESIS}
UNIT=og_zero
STATE=${XDG_RUNTIME_DIR:-/run/user/$(id -u)}/origenesis.state
LOG="$DATA/og_zero.log"

# Already running (from SSH, or a second start): nothing to do; the launcher
# shows its home screen again.
pgrep -x og_zero > /dev/null 2>&1 && exit 3

mkdir -p "$DATA"
# v0.98.11.6: the last start's log (e.g. its "recovery: kept ..." line) stays.
[ -f "$LOG" ] && mv -f "$LOG" "$DATA/og_zero.prev.log"
echo "launch.sh: start $(date +%s.%N)" > "$LOG"

restore() {
  trap - EXIT INT TERM HUP
  systemctl --user stop "$UNIT.service" 2>/dev/null
  [ -n "$PID" ] && kill "$PID" 2>/dev/null
  [ -f "$STATE" ] && "$SESSION" end
}
PID=""
trap restore EXIT
trap 'exit 143' INT TERM HUP

"$SESSION" begin launcher "$@" >> "$LOG" 2>&1  # v0.98.11.5: its notes in the log
systemctl --user reset-failed "$UNIT.service" 2>/dev/null
# v0.99.29: 30 s to end (was 3): a file being saved is brought to the card first.
systemd-run --user --quiet --collect --wait --unit="$UNIT" \
  -p WorkingDirectory="$DATA" -p TimeoutStopSec=30 -p KillSignal=SIGTERM \
  -p StandardOutput=append:"$LOG" -p StandardError=append:"$LOG" \
  -p ExecStopPost="$SESSION end" \
  "$DIR/og_zero" --data "$DATA" --shots "$DATA/Screenshots" --exit-with $$ "$@" < /dev/null > /dev/null 2>&1 &
PID=$!
wait "$PID"
