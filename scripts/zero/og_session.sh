#!/bin/bash
# What og_zero needs around it on the Cardputer Zero, and putting it back
# (v0.98.3). Used by run.sh (SSH) and launch.sh (M5's launcher):
#
#   og_session.sh begin ssh|launcher [og_zero options]
#       remembers the backlight, the codec's mixer controls og_zero changes,
#       whether the launcher runs (ssh), in $XDG_RUNTIME_DIR/origenesis.state;
#       then (not with --audio null / --no-audio) asks PipeWire to let go of
#       the card now (v0.98.11.4) and (ssh) stops the launcher.
#   og_session.sh end
#       puts all of it back and removes the state. The og_zero service runs
#       it as its ExecStopPost, so it runs however og_zero ends (its own end,
#       a crash, kill -9); the start scripts run it too when the service
#       never started. Nothing to put back (no state): does nothing.
#
# v0.98.11.4: PipeWire keeps running, as it does for M5's own apps. It
# closes the card when nothing has played for a few seconds (the sink is
# SUSPENDED); og_zero then opens the card itself (hw:CARD=ES8389Audio).
# `pactl suspend-sink 1` here closes it at once when nothing plays. But the
# launcher keeps a sound stream open for about 10 s after each of its sounds
# (measured; a start from the launcher always falls in it), and PipeWire holds
# the card meanwhile. v0.98.11.5: begin then makes a silent sink of PipeWire's
# own (module-null-sink "og_hold") and moves the streams playing on the card's
# sink there: the card is let go (measured: 0.35 s), the streams live on, and
# nothing is stopped or restarted (no start screen of the launcher). end
# unloads og_hold; PipeWire moves its streams back to the default sink (the
# speaker). og_hold is runtime only: a crash runs end (ExecStopPost), the next
# begin removes one left behind (og_zero not running), a power cut loses it.
# WirePlumber remembers og_hold as the target of a moved stream's application
# (stream-properties); while og_hold is not there it plays on the default sink.
# og_zero waits 2 s more for the card and then tries again every second,
# saying so on the screen, rather than staying silent. While og_zero holds the
# card, a PipeWire client that plays only fails ("Device or resource busy");
# PipeWire opens the card again once og_zero has let go (measured). The
# card's profile is not touched (WirePlumber would save "off": the card off
# after the next boot). PipeWire 'as the way og_zero plays' is SPEC 17's
# candidate (Store support); this is the bridge until then.
#
# Up to v0.98.11.3 PipeWire was stopped; the launcher then lost its sound
# stream for good and was restarted at the end, showing its start screen.
# OG_PIPEWIRE=stop still does that (for comparisons).
#
# The launcher: from SSH it is stopped (it draws on the same panel and reads
# the same keys) and started again. Started from the launcher, og_zero is its
# child; the launcher stops reading the keys and drawing meanwhile and shows
# its home screen when launch.sh returns.
#
# v0.98.10: when install.sh has installed origenesis-perf.service, begin starts
# it (the CPU governor "performance") and end stops it (the governor before
# comes back). polkit lets this user do that without a password; without the
# unit (or with OG_GOVERNOR=keep, for measuring) the governor is left alone.
STATE=${XDG_RUNTIME_DIR:-/run/user/$(id -u)}/origenesis.state
CARD=ES8389Audio
MIXER_CONTROLS=("DACL Playback Volume" "DACR Playback Volume" "Speaker Switch" "PGAL Select" "PGAR Select"
                "ADCL PGA Volume" "ADCR PGA Volume")
PW_SOCKETS="pipewire.socket pipewire-pulse.socket"
PW_SERVICES="pipewire.service wireplumber.service pipewire-pulse.service filter-chain.service"
PERF_UNIT=origenesis-perf.service
SINK=alsa_output.platform-sound.stereo-fallback
HOLD=og_hold

end_session() {
  [ -f "$STATE" ] || return 0
  # shellcheck disable=SC1090
  . "$STATE"
  # og_zero puts the mixer back itself when it ends normally (and knows when
  # the headphones changed meanwhile); after a crash or a kill, the first values.
  if [ "${SERVICE_RESULT:-}" != "success" ] && [ "$STOP_PW" = 1 ]; then
    local i
    for i in "${!MIXER_CONTROLS[@]}"; do
      [ -n "${MIXER_WAS[$i]}" ] && amixer -q -c "$CARD" cset name="${MIXER_CONTROLS[$i]}" "${MIXER_WAS[$i]}" 2>/dev/null
    done
  fi
  [ -n "$BL" ] && [ -n "$BL_BEFORE" ] && echo "$BL_BEFORE" > "$BL" 2>/dev/null
  # shellcheck disable=SC2086
  [ -n "$PW_WAS" ] && systemctl --user start $PW_WAS
  [ "${HOLD_USED:-0}" = 1 ] && unload_hold
  [ "${PERF:-0}" = 1 ] && systemctl stop --no-ask-password "$PERF_UNIT" 2>/dev/null
  rm -f "$STATE"
  if [ "$MODE" = ssh ]; then
    [ "$LAUNCHER_STOPPED" = 1 ] && systemctl --user start APPLaunch
  elif [ -n "$PW_WAS" ] && [ "$(systemctl --user is-active APPLaunch 2>/dev/null)" = active ]; then
    # OG_PIPEWIRE=stop only: the launcher lost its sound with PipeWire.
    # --no-block: this may be the launcher's own child (launch.sh) waiting.
    systemctl --user restart --no-block APPLaunch
  fi
  return 0
}

# v0.98.11.5: the silent sink og_hold, by name (also one left behind):
# unloaded, its streams go back to the default sink.
unload_hold() {
  local m
  for m in $(pactl list short modules 2>/dev/null | awk -v h="sink_name=$HOLD" '$2 == "module-null-sink" && index($0, h) {print $1}'); do
    pactl unload-module "$m" 2>/dev/null
  done
}

# v0.98.11.5: the streams that play on the card's sink move to og_hold (made
# here), so PipeWire lets go of the card without stopping anything.
hold_streams() {
  local sid id moved=0
  sid=$(pactl list short sinks 2>/dev/null | awk -v s="$SINK" '$2 == s {print $1}')
  [ -n "$sid" ] || return 1
  pactl list short sinks 2>/dev/null | awk '{print $2}' | grep -qx "$HOLD" ||
    pactl load-module module-null-sink sink_name="$HOLD" sink_properties=node.description="$HOLD" > /dev/null 2>&1 || return 1
  HOLD_USED=1
  save_state
  for id in $(pactl list short sink-inputs 2>/dev/null | awk -v s="$sid" '$2 == s {print $1}'); do
    pactl move-sink-input "$id" "$HOLD" 2>/dev/null && moved=$((moved + 1))
  done
  echo "og_session: the sound card was in use (PipeWire): $moved stream(s) moved to $HOLD" >&2
  return 0
}

save_state() {
  {
    declare -p MODE STOP_PW BL BL_BEFORE PW_WAS PW_SUSPENDED HOLD_USED LAUNCHER_STOPPED PERF
    declare -p MIXER_WAS
  } > "$STATE"
}

# v0.98.11.5: true once nobody has the card's playback device open, checked
# every 0.1 s at most $1 times (no fuser, or no card: true). Only with
# PipeWire kept (it asks PipeWire to let go again meanwhile).
wait_card_free() {
  local idx pcm i
  idx=$(readlink "/proc/asound/$CARD" 2>/dev/null)
  idx=${idx#card}
  pcm=/dev/snd/pcmC${idx}D0p
  [ -n "$idx" ] && [ -e "$pcm" ] && command -v fuser > /dev/null 2>&1 || return 0
  for ((i = 0; i < $1; i++)); do
    fuser -s "$pcm" 2>/dev/null || return 0
    # A stream that has just ended leaves the sink IDLE (the card open for
    # PipeWire's own 5 s): suspended again every 0.5 s.
    ((i % 5 == 0)) && pactl suspend-sink "$SINK" 1 2>/dev/null
    sleep 0.1
  done
  ! fuser -s "$pcm" 2>/dev/null
}

begin_session() {
  local mode=$1
  shift
  # A state left behind (a start that never got its end): put that back first.
  if [ -f "$STATE" ] && ! pgrep -x og_zero > /dev/null 2>&1; then end_session; fi
  # v0.98.11.5: og_hold left behind (og_zero not running): back to the speaker.
  pgrep -x og_zero > /dev/null 2>&1 || unload_hold
  HOLD_USED=0
  STOP_PW=1
  local a prev=""
  for a in "$@"; do
    case "$a" in --no-audio) STOP_PW=0 ;; esac
    [ "$prev" = "--audio" ] && [ "$a" = "null" ] && STOP_PW=0
    prev="$a"
  done
  BL=$(ls -d /sys/class/backlight/*/brightness 2>/dev/null | head -n 1)
  BL_BEFORE=""
  [ -n "$BL" ] && BL_BEFORE=$(cat "$BL" 2>/dev/null)
  MIXER_WAS=()
  local c
  for c in "${MIXER_CONTROLS[@]}"; do
    MIXER_WAS+=("$(amixer -c "$CARD" cget name="$c" 2>/dev/null | sed -n 's/^ *: values=//p')")
  done
  PW_WAS=""
  PW_SUSPENDED=0
  if [ "$STOP_PW" = 1 ] && [ "${OG_PIPEWIRE:-}" != stop ]; then
    # v0.98.11.4: PipeWire stays; it lets go of the card now if nothing plays.
    # Not taken back at the end: "suspend-sink 0" would open the card and keep
    # it open (measured); a client that plays wakes the sink by itself. Just
    # after PipeWire (re)started the sink may not be there yet: tried for 2 s.
    local n
    for n in 1 2 3 4 5 6 7 8 9 10; do
      pactl suspend-sink "$SINK" 1 2>/dev/null && { PW_SUSPENDED=1; break; }
      sleep 0.2
    done
  fi
  LAUNCHER_STOPPED=0
  [ "$mode" = ssh ] && [ "$(systemctl --user is-active APPLaunch 2>/dev/null)" = active ] && LAUNCHER_STOPPED=1
  MODE=$mode
  PERF=0
  if [ "${OG_GOVERNOR:-}" != keep ] && [ -f "/etc/systemd/system/$PERF_UNIT" ]; then
    if systemctl start --no-ask-password "$PERF_UNIT" 2>/dev/null; then
      PERF=1
    else
      echo "og_session: could not start $PERF_UNIT (the governor stays as it is; install.sh --status)" >&2
    fi
  fi
  save_state
  [ "$LAUNCHER_STOPPED" = 1 ] && systemctl --user stop APPLaunch
  if [ "$STOP_PW" = 1 ] && [ "${OG_PIPEWIRE:-}" != stop ]; then
    # v0.98.11.5: still held (the launcher's stream): its streams to og_hold,
    # then up to 2 s more for the card (og_zero tries again after that).
    if ! wait_card_free 5; then
      hold_streams && ! wait_card_free 20 &&
        echo "og_session: the sound card is still in use (not by PipeWire's streams)" >&2
    fi
  fi
  if [ "$STOP_PW" = 1 ] && [ "${OG_PIPEWIRE:-}" = stop ]; then
    local u
    for u in $PW_SOCKETS $PW_SERVICES; do
      [ "$(systemctl --user is-active "$u" 2>/dev/null)" = "active" ] && PW_WAS="$PW_WAS $u"
    done
    save_state
  fi
  # Sockets first, or a client would start the services again.
  # shellcheck disable=SC2086
  [ -n "$PW_WAS" ] && systemctl --user stop $PW_SOCKETS $PW_SERVICES
  return 0
}

case "${1:-}" in
  begin) shift; begin_session "$@" ;;
  end) end_session ;;
  *) echo "usage: og_session.sh begin ssh|launcher [og_zero options] | end" >&2; exit 2 ;;
esac
