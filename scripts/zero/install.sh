#!/bin/bash
# Installs what ORIGENESIS needs from the system on the Cardputer Zero
# (v0.98.10, SPEC 19 #139, docs/INSTALL.md), and takes it all away again.
#
#   ~/ORIGENESIS/bin/install.sh [--yes] [--dry-run]
#   ~/ORIGENESIS/bin/install.sh --status
#   ~/ORIGENESIS/bin/uninstall.sh [--yes] [--dry-run] [--delete-data] [--delete-program]
#       (the same as install.sh --uninstall ...)
#
# Run it as the user who plays ORIGENESIS (not as root): the parts that need
# root are done with sudo. It lists what it will change and how to put it
# back, and asks first (--yes: does not ask; --dry-run: only lists). What is
# already there is left alone, so running it twice changes nothing. What it
# installed is recorded in ~/.local/state/origenesis/installed.list.
#
# What it installs (all of it ORIGENESIS's own files; nothing else is edited):
#   1. /usr/local/lib/origenesis/origenesis-governor and
#      /etc/systemd/system/origenesis-perf.service: the CPU governor
#      "performance" while og_zero runs, the one before put back after
#      (og_session.sh starts and stops the unit; never at boot)
#   2. /etc/polkit-1/rules.d/50-origenesis.rules: this user may start and
#      stop origenesis-perf.service (only that unit) without a password
#   3. /etc/systemd/system/user@UID.service.d/30-origenesis.conf: this user's
#      services may lock 64 MiB of memory (og_zero locks its code and the
#      engine's own memory, never the material) and use real-time priority 20
#      (after the next reboot)
#   4. /usr/share/APPLaunch/applications/origenesis.desktop and its icon:
#      ORIGENESIS in M5's launcher
#
# The data (~/ORIGENESIS/Patches, Samples, Tapes, Images ... ) is never
# touched by install.sh; uninstall.sh asks before deleting it.
#
# Tests: OG_INSTALL_ROOT=DIR puts every system path under DIR and runs
# without sudo or systemctl (tests/install_test.sh).
set -euo pipefail

BIN=$(cd "$(dirname "$0")" && pwd)
SYS=${OG_INSTALL_ROOT:-}
TEST=0
[ -n "$SYS" ] && TEST=1
USER_NAME=${OG_INSTALL_USER:-$(id -un)}
USER_ID=${OG_INSTALL_UID:-$(id -u)}
HOME_DIR=${OG_INSTALL_HOME:-$HOME}
STATE_DIR=${OG_INSTALL_STATE:-${XDG_STATE_HOME:-$HOME_DIR/.local/state}/origenesis}
LIST="$STATE_DIR/installed.list"
DATA=${OG_DATA:-$HOME_DIR/ORIGENESIS}
MEMLOCK=64M
RTPRIO=20

MODE=install
YES=0
DRY=0
DEL_DATA=0
DEL_PROGRAM=0
for a in "$@"; do
  case "$a" in
    --uninstall) MODE=uninstall ;;
    --status) MODE=status ;;
    --yes|-y) YES=1 ;;
    --dry-run) DRY=1 ;;
    --delete-data) DEL_DATA=1 ;;
    --delete-program) DEL_PROGRAM=1 ;;
    -h|--help) sed -n '2,33p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "unknown option: $a (see --help)" >&2; exit 2 ;;
  esac
done

if [ "$TEST" = 0 ] && [ "$(id -u)" = 0 ]; then
  echo "Run this as the user who plays ORIGENESIS, not as root (it uses sudo where it must)." >&2
  exit 2
fi
SUDO=""
[ "$TEST" = 0 ] && SUDO=sudo
# Tests: a stand-in for sudo (tests/install_test.sh opens a folder only it may read).
[ "$TEST" = 1 ] && SUDO=${OG_INSTALL_SUDO:-}
# v0.98.10: looking into a folder this user cannot read (/etc/polkit-1/rules.d
# is root:polkitd 750) goes through sudo: install / uninstall may ask for the
# password once; --status never asks (sudo -n) and shows "hidden" instead.
PEEK=$SUDO
[ "$MODE" = status ] && [ -n "$SUDO" ] && PEEK="$SUDO -n"

GOV_HELPER="$SYS/usr/local/lib/origenesis/origenesis-governor"
GOV_UNIT="$SYS/etc/systemd/system/origenesis-perf.service"
POLKIT="$SYS/etc/polkit-1/rules.d/50-origenesis.rules"
LIMITS_DIR="$SYS/etc/systemd/system/user@$USER_ID.service.d"
LIMITS="$LIMITS_DIR/30-origenesis.conf"
LAUNCHER_DIR="$SYS/usr/share/APPLaunch"
DESKTOP="$LAUNCHER_DIR/applications/origenesis.desktop"
ICON="$LAUNCHER_DIR/share/images/origenesis_100.png"
ALL_FILES=("$GOV_HELPER" "$GOV_UNIT" "$POLKIT" "$LIMITS" "$DESKTOP" "$ICON")

TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

# --- What each file should hold ----------------------------------------------
make_polkit() {
  cat << EOF
// ORIGENESIS (install.sh, v0.98.10): the user "$USER_NAME" may start and stop
// origenesis-perf.service (the CPU governor "performance" while og_zero
// runs) without a password. Nothing else. Removed by uninstall.sh.
polkit.addRule(function(action, subject) {
  if (action.id == "org.freedesktop.systemd1.manage-units" &&
      action.lookup("unit") == "origenesis-perf.service" &&
      (action.lookup("verb") == "start" || action.lookup("verb") == "stop") &&
      subject.user == "$USER_NAME") {
    return polkit.Result.YES;
  }
});
EOF
}
make_limits() {
  cat << EOF
# ORIGENESIS (install.sh, v0.98.10): og_zero locks its code and the engine's
# own memory (about 31 MiB with the looper; never the material) so a full
# memory cannot push them out to swap, and its audio thread runs at real-time
# priority 20. Takes effect after a reboot. Removed by uninstall.sh.
[Service]
LimitMEMLOCK=$MEMLOCK
LimitRTPRIO=$RTPRIO
EOF
}
make_desktop() {
  sed -e "s|^Exec=.*|Exec=$BIN/launch.sh|" "$BIN/origenesis.desktop"
}
# Writes the wanted content of file $1 to $2; false when it does not apply here.
wanted() {
  case "$1" in
    "$GOV_HELPER") cp "$BIN/origenesis-governor" "$2" ;;
    "$GOV_UNIT") cp "$BIN/origenesis-perf.service" "$2" ;;
    "$POLKIT") make_polkit > "$2" ;;
    "$LIMITS") make_limits > "$2" ;;
    "$DESKTOP") [ -d "$LAUNCHER_DIR" ] || return 1; make_desktop > "$2" ;;
    "$ICON") [ -d "$LAUNCHER_DIR" ] || return 1; cp "$BIN/origenesis_100.png" "$2" ;;
  esac
}
mode_of() {
  case "$1" in "$GOV_HELPER") echo 755 ;; *) echo 644 ;; esac
}
what_of() {
  case "$1" in
    "$GOV_HELPER") echo "the governor helper (run by origenesis-perf.service as root)" ;;
    "$GOV_UNIT") echo "the unit: governor \"performance\" while og_zero runs (not at boot)" ;;
    "$POLKIT") echo "polkit: \"$USER_NAME\" may start / stop origenesis-perf.service only" ;;
    "$LIMITS") echo "this user's services: memory lock $MEMLOCK, real-time priority $RTPRIO (after a reboot)" ;;
    "$DESKTOP") echo "M5's launcher: the ORIGENESIS entry (Exec=$BIN/launch.sh)" ;;
    "$ICON") echo "M5's launcher: the ORIGENESIS icon" ;;
  esac
}
show() {  # a system path as the user will see it
  if [ "$TEST" = 1 ]; then echo "${1#"$SYS"}"; else echo "$1"; fi
}

# --- Status ------------------------------------------------------------------
# The folder of FILE exists but this user cannot look into it.
hidden() {
  local d
  d=$(dirname "$1")
  [ -d "$d" ] && { [ ! -x "$d" ] || [ ! -r "$d" ]; }
}
# Can sudo look into the folder of FILE (false: no sudo, or a password -n may not ask)?
can_peek() {
  [ -n "$PEEK" ] && $PEEK test -d "$(dirname "$1")" 2> /dev/null
}
# exists FILE -> 0 there, 1 not there, 2 cannot tell (hidden, no sudo)
exists() {
  if hidden "$1"; then
    can_peek "$1" || return 2
    $PEEK test -e "$1" && return 0
    return 1
  fi
  [ -e "$1" ]
}
# state_of FILE -> new | same | update | hidden | n/a
state_of() {
  local f=$1 w="$TMP/wanted" e=0
  if ! wanted "$f" "$w" 2> /dev/null; then echo "n/a"; return; fi
  exists "$f" || e=$?
  case "$e" in
    1) echo new ;;
    2) echo hidden ;;
    *)
      if hidden "$f"; then
        if $PEEK cmp -s "$w" "$f"; then echo same; else echo update; fi
      elif cmp -s "$w" "$f"; then echo same
      else echo update; fi
      ;;
  esac
}

og_running() {
  [ "$TEST" = 1 ] && return 1
  pgrep -x og_zero > /dev/null 2>&1
}

confirm() {  # question -> 0 yes
  [ "$YES" = 1 ] && return 0
  if [ ! -t 0 ]; then
    echo "(no terminal to ask: nothing done; run it from a terminal, or with --yes)" >&2
    return 1
  fi
  local r
  read -r -p "$1 [y/N] " r
  case "$r" in y|Y|yes|YES) return 0 ;; *) return 1 ;; esac
}

record() {  # path sha
  mkdir -p "$STATE_DIR"
  [ -f "$LIST" ] || printf '# ORIGENESIS install.sh: files it placed (uninstall.sh removes them)\n# date path sha256\n' > "$LIST"
  grep -v -F " $(show "$1") " "$LIST" > "$LIST.tmp" || true
  echo "$(date +%Y-%m-%dT%H:%M:%S) $(show "$1") $2" >> "$LIST.tmp"
  mv "$LIST.tmp" "$LIST"
}

# Says once why sudo may ask for the password before anything is listed.
note_hidden() {
  local f
  for f in "${ALL_FILES[@]}"; do
    if hidden "$f"; then
      echo "($(show "$(dirname "$f")") can only be read by root: sudo looks into it)"
      return
    fi
  done
}

# --- install -----------------------------------------------------------------
do_install() {
  local f s changes=0 need_reboot=0 need_launcher=0 need_reload=0
  for need in origenesis-governor origenesis-perf.service origenesis.desktop origenesis_100.png og_zero launch.sh og_session.sh; do
    [ -e "$BIN/$need" ] || { echo "missing: $BIN/$need (copy the whole bin folder first)" >&2; exit 1; }
  done
  echo "ORIGENESIS install (for the user \"$USER_NAME\", uid $USER_ID; program: $BIN)"
  note_hidden
  echo
  printf '  %-7s %s\n' "STATE" "FILE"
  for f in "${ALL_FILES[@]}"; do
    s=$(state_of "$f")
    case "$s" in
      hidden) echo "cannot look into $(show "$(dirname "$f")") (sudo did not work): nothing changed" >&2; exit 1 ;;
      n/a) printf '  %-7s %s\n          (no M5 launcher on this system: skipped)\n' "-" "$(show "$f")"; continue ;;
      same) printf '  %-7s %s\n' "already" "$(show "$f")" ;;
      new|update)
        printf '  %-7s %s\n          %s\n          undo: sudo rm %s\n' "$s" "$(show "$f")" "$(what_of "$f")" "$(show "$f")"
        changes=$((changes + 1))
        case "$f" in
          "$LIMITS") need_reboot=1; need_reload=1 ;;
          "$GOV_UNIT") need_reload=1 ;;
          "$DESKTOP"|"$ICON") need_launcher=1 ;;
        esac
        ;;
    esac
  done
  echo
  if [ "$changes" = 0 ]; then
    echo "Everything is already installed: nothing to do."
    return 0
  fi
  [ "$need_reload" = 1 ] && echo "  then: sudo systemctl daemon-reload"
  [ "$need_launcher" = 1 ] && echo "  then: systemctl --user restart APPLaunch (the launcher shows the entry)"
  [ "$need_reboot" = 1 ] && echo "  the memory lock and real-time limits take effect after a reboot"
  echo "  everything above is undone by: $BIN/uninstall.sh"
  echo
  [ "$DRY" = 1 ] && { echo "(--dry-run: nothing changed)"; return 0; }
  confirm "Install these $changes file(s)?" || { echo "Nothing changed."; return 1; }

  for f in "${ALL_FILES[@]}"; do
    s=$(state_of "$f")
    case "$s" in new|update) ;; *) continue ;; esac
    wanted "$f" "$TMP/w"
    if [ "$TEST" = 1 ]; then
      $SUDO mkdir -p "$(dirname "$f")"
      $SUDO cp "$TMP/w" "$f"
      $SUDO chmod "$(mode_of "$f")" "$f"
    else
      $SUDO install -D -o root -g root -m "$(mode_of "$f")" "$TMP/w" "$f"
    fi
    record "$f" "$(sha256sum < "$TMP/w" | cut -c1-64)"
    echo "installed: $(show "$f")"
  done
  if [ "$TEST" = 0 ]; then
    [ "$need_reload" = 1 ] && $SUDO systemctl daemon-reload
    if [ "$need_launcher" = 1 ] && [ "$(systemctl --user is-active APPLaunch 2> /dev/null)" = active ] && ! og_running; then
      systemctl --user restart --no-block APPLaunch
    fi
  fi
  echo
  echo "Done. Recorded in $LIST"
  [ "$need_reboot" = 1 ] && echo "Reboot once (sudo reboot) for the memory lock limit; check with: $BIN/install.sh --status"
  return 0
}

# --- uninstall ---------------------------------------------------------------
do_uninstall() {
  local f present=() listed=""
  [ -f "$LIST" ] && listed=$(grep -v '^#' "$LIST" | awk '{print $2}' || true)
  echo "ORIGENESIS uninstall (for the user \"$USER_NAME\", uid $USER_ID)"
  note_hidden
  echo
  local e
  for f in "${ALL_FILES[@]}"; do
    e=0
    exists "$f" || e=$?
    case "$e" in
      0) present+=("$f") ;;
      2) echo "cannot look into $(show "$(dirname "$f")") (sudo did not work): nothing changed" >&2; exit 1 ;;
    esac
  done
  if og_running; then
    echo "og_zero is running: end it first (keep holding ESC; or: systemctl --user stop og_zero)." >&2
    exit 3
  fi
  if [ "${#present[@]}" = 0 ]; then
    echo "  no ORIGENESIS system files are installed."
  else
    for f in "${present[@]}"; do
      local how="placed by install.sh"
      echo "$listed" | grep -q -x -F "$(show "$f")" || how="not in the record (placed by hand or by an older version)"
      printf '  remove  %s\n          %s; %s\n' "$(show "$f")" "$(what_of "$f")" "$how"
    done
    echo
    echo "  first:  sudo systemctl stop origenesis-perf.service (the governor goes back), if it runs"
    echo "  then:   sudo systemctl daemon-reload; systemctl --user restart APPLaunch"
    echo "  the memory lock / real-time limits go back after the next reboot"
    echo "  to put it back: $BIN/install.sh"
  fi
  echo
  local data_items=()
  if [ -d "$DATA" ]; then
    local d
    for d in "$DATA"/* "$DATA"/.[!.]*; do
      [ -e "$d" ] || continue
      [ "$d" = "$DATA/bin" ] && continue
      data_items+=("$d")
    done
  fi
  [ "$DRY" = 1 ] && { echo "(--dry-run: nothing changed)"; return 0; }
  if [ "${#present[@]}" -gt 0 ]; then
    confirm "Remove these ${#present[@]} file(s)?" || { echo "Nothing changed."; return 1; }
    if [ "$TEST" = 0 ] && [ -e "$GOV_UNIT" ] && systemctl is-active --quiet origenesis-perf.service 2> /dev/null; then
      $SUDO systemctl stop origenesis-perf.service || true
    fi
    for f in "${present[@]}"; do
      $SUDO rm -f "$f"
      echo "removed: $(show "$f")"
    done
    # Folders only when empty (user@UID.service.d may hold M5's own settings).
    $SUDO rmdir "$(dirname "$GOV_HELPER")" 2> /dev/null || true
    $SUDO rmdir "$LIMITS_DIR" 2> /dev/null || true
    if [ "$TEST" = 0 ]; then
      $SUDO systemctl daemon-reload || true
      [ "$(systemctl --user is-active APPLaunch 2> /dev/null)" = active ] && systemctl --user restart --no-block APPLaunch
    fi
  fi
  rm -f "$LIST"
  rmdir "$STATE_DIR" 2> /dev/null || true

  # The data and the program: only when asked (the default keeps them).
  if [ "${#data_items[@]}" -gt 0 ]; then
    local del=0
    if [ "$DEL_DATA" = 1 ]; then del=1
    elif [ "$YES" = 0 ]; then
      echo
      echo "Your data in $DATA (patches, samples, tapes, images, loops, settings):"
      printf '  %s\n' "${data_items[@]##*/}"
      confirm "Delete your data too? (it cannot be undone)" && del=1
    fi
    if [ "$del" = 1 ]; then
      case "$DATA" in /|"$HOME_DIR"|"$HOME_DIR"/) echo "refusing to delete $DATA" >&2; exit 1 ;; esac
      rm -rf -- "${data_items[@]}"
      echo "deleted the data in $DATA"
    else
      echo "kept the data in $DATA"
    fi
  fi
  if [ -d "$DATA/bin" ]; then
    local delp=0
    if [ "$DEL_PROGRAM" = 1 ]; then delp=1
    elif [ "$YES" = 0 ]; then
      confirm "Delete the program ($DATA/bin) too?" && delp=1
    fi
    if [ "$delp" = 1 ]; then
      case "$DATA" in /|"$HOME_DIR"|"$HOME_DIR"/) echo "refusing to delete $DATA/bin" >&2; exit 1 ;; esac
      rm -rf -- "$DATA/bin"
      rmdir "$DATA" 2> /dev/null || true
      echo "deleted the program"
    else
      echo "kept the program in $DATA/bin"
    fi
  fi
  echo "Done."
  return 0
}

# --- status ------------------------------------------------------------------
do_status() {
  local f s
  echo "ORIGENESIS system files (user \"$USER_NAME\", uid $USER_ID):"
  for f in "${ALL_FILES[@]}"; do
    s=$(state_of "$f")
    case "$s" in
      same) s="installed" ;;
      new) s="missing" ;;
      update) s="differs" ;;
    esac
    printf '  %-9s %s\n' "$s" "$(show "$f")"
  done
  for f in "${ALL_FILES[@]}"; do
    if [ "$(state_of "$f")" = hidden ]; then
      echo "  (hidden: only root can read $(show "$(dirname "$f")"); to see it: sudo -v, then --status again)"
      break
    fi
  done
  [ "$TEST" = 1 ] && return 0
  echo "Now:"
  echo "  governor: $(cat /sys/devices/system/cpu/cpufreq/policy0/scaling_governor 2> /dev/null || echo '?')" \
    "(origenesis-perf.service: $(systemctl is-active origenesis-perf.service 2> /dev/null || true))"
  echo "  user services: memory lock $(systemctl show "user@$USER_ID.service" -p LimitMEMLOCK --value 2> /dev/null || echo '?') bytes," \
    "real-time priority $(systemctl show "user@$USER_ID.service" -p LimitRTPRIO --value 2> /dev/null || echo '?')"
  echo "  (the limits change after a reboot; og_zero's log shows what it locked: \"memory locked: ...\")"
}

case "$MODE" in
  install) do_install ;;
  uninstall) do_uninstall ;;
  status) do_status ;;
esac
