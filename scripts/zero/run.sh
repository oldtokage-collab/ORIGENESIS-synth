#!/bin/bash
# Starts og_zero on the Cardputer Zero from SSH (this file is copied next to it
# by scripts/zero/deploy.sh); launch.sh starts it from M5's launcher:
#
#   ssh -t user@device ORIGENESIS/bin/run.sh [og_zero options]
#
# While og_zero runs, and put back however it ends (og_session.sh, run as
# the og_zero service's ExecStopPost from v0.98.3):
#   - M5's launcher (APPLaunch) is stopped: it draws on the same panel and
#     reads the same keys;
#   - PipeWire keeps running (v0.98.11.4) and lets go of the sound card, which
#     og_zero opens itself (og_session.sh moves PipeWire's streams to a silent sink if they hold it, og_zero waits 2 s and then tries every second);
#     OG_PIPEWIRE=stop stops PipeWire instead, as up to v0.98.11.3;
#   - the backlight is set by og_zero and put back;
#   - the codec's mixer controls og_zero changes: og_zero puts them back
#     itself, og_session.sh after a crash or a kill.
#
# v0.98.1: og_zero runs as a transient user service (systemd-run), because a
# user service may use real-time priority (SCHED_FIFO up to 20 on the device
# as delivered) and an SSH shell may not (ulimit -r is 0). Its output still
# comes to this terminal (--pipe).
#
# How it ends:
#   - ESC held on the device (2.5 s; v0.98.11.6)
#   - Ctrl+C in the terminal that started it
#   - the terminal window closed, the SSH connection lost (SIGHUP)
#   - from another session:  systemctl --user stop og_zero   (or pkill -TERM -x og_zero)
#   - og_zero ending by itself (an error, a crash, kill -9)
#   - v0.98.3: this script killed (even with SIGKILL): og_zero sees it gone
#     (--exit-with) and ends, and the service puts everything back
#
# Only one og_zero at a time.
DIR=$(cd "$(dirname "$0")" && pwd)
DATA=${OG_DATA:-$HOME/ORIGENESIS}
UNIT=og_zero
STATE=${XDG_RUNTIME_DIR:-/run/user/$(id -u)}/origenesis.state

# v0.98.13: --reset-settings backs up settings.json, writes defaults and exits
# without touching the display, audio, or PipeWire (safe over non-TTY SSH).
for a in "$@"; do
  if [ "$a" = "--reset-settings" ]; then
    if pgrep -x og_zero > /dev/null 2>&1; then
      echo "og_zero is currently running; stop it before --reset-settings." >&2
      exit 3
    fi
    exec "$DIR/og_zero" --data "$DATA" --reset-settings
  fi
done

if pgrep -x og_zero > /dev/null 2>&1; then
  echo "og_zero is already running (pid $(pgrep -x og_zero | tr '\n' ' ')): it has the screen and the keys." >&2
  echo "Stop it first:  systemctl --user stop og_zero   (or pkill -TERM -x og_zero)" >&2
  exit 3
fi

PID=""
restore() {
  trap - EXIT INT TERM HUP
  # og_zero first (SIGTERM; systemd sends SIGKILL after 30 s); its
  # ExecStopPost puts everything back.
  systemctl --user stop "$UNIT.service" 2>/dev/null
  [ -n "$PID" ] && kill "$PID" 2>/dev/null
  # The service never started (or never got to its clean-up): here.
  [ -f "$STATE" ] && "$DIR/og_session.sh" end
}
# A signal: tell og_zero to end; the wait below goes on until it has.
stop() {
  STOPPING=$((STOPPING + 1))
  systemctl --user kill --signal=SIGTERM "$UNIT.service" 2>/dev/null
  # Asked three times and still there: it hangs.
  [ "$STOPPING" -ge 3 ] && systemctl --user kill --signal=SIGKILL "$UNIT.service" 2>/dev/null
}
STOPPING=0
trap restore EXIT
trap stop INT TERM HUP

"$DIR/og_session.sh" begin ssh "$@"
systemctl --user reset-failed "$UNIT.service" 2>/dev/null

# --pipe: og_zero's output comes here; the call ends when og_zero ends (and
# its clean-up has run), with its exit code. The working folder is this one,
# so relative paths (--report) mean what they say.
systemd-run --user --quiet --collect --pipe --unit="$UNIT" \
  -p WorkingDirectory="$PWD" -p TimeoutStopSec=30 -p KillSignal=SIGTERM \
  -p ExecStopPost="$DIR/og_session.sh end" \
  "$DIR/og_zero" --data "$DATA" --shots "$DATA/Screenshots" --exit-with $$ "$@" &
PID=$!

RC=1
while :; do
  wait "$PID"
  RC=$?
  kill -0 "$PID" 2>/dev/null || break   # systemd-run has ended (not just a signal interrupting the wait)
  # Told to end and still running after 30 s: it hangs. (v0.99.29: 30 s, was
  # 3: it waits until a file being saved is on the card. Ctrl+C three times
  # ends it at once.)
  if [ "$STOPPING" -gt 0 ]; then
    for _ in $(seq 100); do
      kill -0 "$PID" 2>/dev/null || break
      [ "$STOPPING" -ge 3 ] && break
      sleep 0.3
    done
    systemctl --user kill --signal=SIGKILL "$UNIT.service" 2>/dev/null
  fi
done
exit "$RC"
