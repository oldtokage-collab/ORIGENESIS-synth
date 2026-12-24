#!/bin/bash
# v0.98.10: install.sh / uninstall.sh / origenesis-governor in a fake system
# folder (OG_INSTALL_ROOT): installing twice changes nothing, uninstall takes
# back every file it placed and nothing else, the data stays unless asked.
# Run by CTest (install_scripts) or by hand: bash tests/install_test.sh [TMPDIR]
set -u
SRC=$(cd "$(dirname "$0")/.." && pwd)
BASE=${1:-$(mktemp -d)}
T="$BASE/install_test_$$"
rm -rf "$T"
mkdir -p "$T"
T=$(cd "$T" && pwd)  # the form install.sh sees (C:/... from CTest -> /c/...)
FAILS=0
check() {  # description, command...
  local what=$1
  shift
  if "$@" > /dev/null 2>&1; then echo "ok   $what"; else echo "FAIL $what"; FAILS=$((FAILS + 1)); fi
}
not() { ! "$@"; }

SYS="$T/sys"
H="$T/home"
BIN="$H/ORIGENESIS/bin"
mkdir -p "$BIN" "$H/ORIGENESIS/Patches" "$H/ORIGENESIS/Samples"
echo '{}' > "$H/ORIGENESIS/Patches/my.json"
echo 'x' > "$H/ORIGENESIS/settings.json"
for f in install.sh uninstall.sh origenesis-governor origenesis-perf.service origenesis.desktop launch.sh og_session.sh; do
  cp "$SRC/scripts/zero/$f" "$BIN/"
done
cp "$SRC/assets/launcher/origenesis_100.png" "$BIN/"
echo fake > "$BIN/og_zero"
# What is on the system before (M5's own files) and must stay.
mkdir -p "$SYS/etc/systemd/system/user@1000.service.d" "$SYS/usr/share/APPLaunch/applications" "$SYS/usr/share/APPLaunch/share/images"
echo '[Service]' > "$SYS/etc/systemd/system/user@1000.service.d/20-rtkit-order.conf"
echo '[Desktop Entry]' > "$SYS/usr/share/APPLaunch/applications/camera_app.desktop"

export OG_INSTALL_ROOT="$SYS" OG_INSTALL_USER=player OG_INSTALL_UID=1000 OG_INSTALL_HOME="$H"
export OG_INSTALL_STATE="$H/.local/state/origenesis"
LIST="$OG_INSTALL_STATE/installed.list"
FILES=(usr/local/lib/origenesis/origenesis-governor etc/systemd/system/origenesis-perf.service
       etc/polkit-1/rules.d/50-origenesis.rules etc/systemd/system/user@1000.service.d/30-origenesis.conf
       usr/share/APPLaunch/applications/origenesis.desktop usr/share/APPLaunch/share/images/origenesis_100.png)
all_present() { local f; for f in "${FILES[@]}"; do [ -f "$SYS/$f" ] || return 1; done; }
none_present() { local f; for f in "${FILES[@]}"; do [ ! -e "$SYS/$f" ] || return 1; done; }
sysfiles() { (cd "$SYS" && find . -type f | sort | xargs sha256sum) }
snapshot() { sysfiles; sha256sum "$LIST" 2> /dev/null; }

# --- without a terminal and without --yes: nothing changes ---
bash "$BIN/install.sh" < /dev/null > "$T/o0.txt" 2>&1
check "install without --yes and no terminal: refuses" not test $? -eq 0
check "  ... and changes nothing" none_present
bash "$BIN/install.sh" --dry-run > "$T/o_dry.txt" 2>&1
check "--dry-run lists the 6 files as new" test "$(grep -c '^  new ' "$T/o_dry.txt")" -eq 6
check "--dry-run shows how to undo" grep -q 'undo: sudo rm /etc/polkit-1/rules.d/50-origenesis.rules' "$T/o_dry.txt"
check "--dry-run changes nothing" none_present

# --- install ---
check "install --yes" bash "$BIN/install.sh" --yes
check "all 6 files are installed" all_present
check "polkit: this user, this unit, start / stop only" grep -q 'subject.user == "player"' "$SYS/etc/polkit-1/rules.d/50-origenesis.rules"
check "polkit: the unit" grep -q 'action.lookup("unit") == "origenesis-perf.service"' "$SYS/etc/polkit-1/rules.d/50-origenesis.rules"
check "limits: memory lock 64M" grep -q '^LimitMEMLOCK=64M$' "$SYS/etc/systemd/system/user@1000.service.d/30-origenesis.conf"
check "limits: real-time priority 20" grep -q '^LimitRTPRIO=20$' "$SYS/etc/systemd/system/user@1000.service.d/30-origenesis.conf"
check "launcher entry runs this bin's launch.sh" grep -q "^Exec=$BIN/launch.sh\$" "$SYS/usr/share/APPLaunch/applications/origenesis.desktop"
check "the unit is never started at boot (no [Install])" not grep -q '^\[Install\]' "$SYS/etc/systemd/system/origenesis-perf.service"
check "the record lists the 6 files" test "$(grep -vc '^#' "$LIST")" -eq 6
check "M5's files are untouched" test -f "$SYS/etc/systemd/system/user@1000.service.d/20-rtkit-order.conf"

# --- install again: nothing changes ---
before=$(snapshot)
sys_before=$(sysfiles)
bash "$BIN/install.sh" --yes > "$T/o2.txt" 2>&1
check "install twice: exit 0" test $? -eq 0
check "install twice: 'nothing to do'" grep -q 'nothing to do' "$T/o2.txt"
check "install twice: files and record unchanged" test "$before" = "$(snapshot)"
check "--status: 6 installed" test "$(bash "$BIN/install.sh" --status | grep -c '^  installed ')" -eq 6

# --- a changed file is shown as such and put right ---
echo '// edited' >> "$SYS/etc/polkit-1/rules.d/50-origenesis.rules"
bash "$BIN/install.sh" --dry-run > "$T/o3.txt" 2>&1
check "an edited file shows as 'update'" grep -q '^  update  /etc/polkit-1/rules.d/50-origenesis.rules' "$T/o3.txt"
check "install puts it right" bash "$BIN/install.sh" --yes
check "  ... same files as before" test "$sys_before" = "$(sysfiles)"

# --- uninstall: every file goes, nothing else, the data stays ---
bash "$BIN/uninstall.sh" --dry-run > "$T/o4.txt" 2>&1
check "uninstall --dry-run lists 6 removals" test "$(grep -c '^  remove ' "$T/o4.txt")" -eq 6
check "uninstall --dry-run changes nothing" all_present
check "uninstall --yes" bash "$BIN/uninstall.sh" --yes
check "all 6 files are gone" none_present
check "the empty origenesis folder is gone" test ! -e "$SYS/usr/local/lib/origenesis"
check "M5's user@1000 settings stay" test -f "$SYS/etc/systemd/system/user@1000.service.d/20-rtkit-order.conf"
check "M5's launcher entries stay" test -f "$SYS/usr/share/APPLaunch/applications/camera_app.desktop"
check "the record is gone" test ! -e "$LIST"
check "the data stays (--yes does not delete it)" test -f "$H/ORIGENESIS/Patches/my.json"
check "the program stays" test -f "$BIN/og_zero"
check "uninstall again: exit 0" bash "$BIN/uninstall.sh" --yes
check "uninstall again: 'no ORIGENESIS system files'" sh -c "bash '$BIN/uninstall.sh' --yes | grep -q 'no ORIGENESIS system files'"

# --- a folder the install created is removed when empty ---
rm -rf "$SYS/etc/systemd/system/user@1000.service.d"
check "install (no user@1000.service.d before)" bash "$BIN/install.sh" --yes
check "uninstall removes the folder it emptied" sh -c "bash '$BIN/uninstall.sh' --yes > /dev/null && test ! -e '$SYS/etc/systemd/system/user@1000.service.d'"

# --- the data only when asked ---
bash "$BIN/install.sh" --yes > /dev/null 2>&1
check "uninstall --yes --delete-data" bash "$BIN/uninstall.sh" --yes --delete-data
check "  ... the data is deleted" test ! -e "$H/ORIGENESIS/Patches"
check "  ... the program is kept" test -f "$BIN/og_zero"

# --- no M5 launcher: its two files are skipped ---
rm -rf "$SYS/usr/share/APPLaunch"
check "install without M5's launcher" bash "$BIN/install.sh" --yes
check "  ... no launcher files" test ! -e "$SYS/usr/share/APPLaunch"
check "  ... 4 files recorded" test "$(grep -vc '^#' "$LIST")" -eq 4
bash "$BIN/uninstall.sh" --yes > /dev/null 2>&1
check "  ... uninstall takes them" test ! -e "$SYS/etc/systemd/system/origenesis-perf.service"

# --- v0.98.10: a folder only root can read (/etc/polkit-1/rules.d is root:polkitd 750) ---
# A stand-in for sudo opens the folder for its one command; with -n and
# FAKE_SUDO_N_FAILS it fails as sudo -n does when it would need a password.
# Linux only (on Windows a folder cannot be made unreadable).
SYS2="$T/sys2"
HID="$SYS2/etc/polkit-1/rules.d"
mkdir -p "$HID" "$SYS2/usr/share/APPLaunch/applications" "$SYS2/usr/share/APPLaunch/share/images"
chmod 000 "$HID"
if ls "$HID" > /dev/null 2>&1; then
  chmod 755 "$HID"
  echo "skip hidden-folder checks (this system cannot make a folder unreadable)"
else
  FAKE="$T/fakesudo"
  cat > "$FAKE" << 'EOF'
#!/bin/bash
if [ "${1:-}" = -n ]; then
  shift
  [ -n "${FAKE_SUDO_N_FAILS:-}" ] && exit 1
fi
chmod 755 "$FAKE_SUDO_HIDDEN"
"$@"
rc=$?
chmod 000 "$FAKE_SUDO_HIDDEN"
exit $rc
EOF
  chmod +x "$FAKE"
  P2="$SYS2/etc/polkit-1/rules.d/50-origenesis.rules"
  hid_has() { "$FAKE" test -e "$P2"; }
  (
    export OG_INSTALL_ROOT="$SYS2" OG_INSTALL_SUDO="$FAKE" FAKE_SUDO_HIDDEN="$HID"
    export OG_INSTALL_STATE="$T/state2"
    bash "$BIN/install.sh" --dry-run > "$T/h0.txt" 2>&1
    check "hidden: --dry-run says sudo looks into the folder" grep -q 'can only be read by root' "$T/h0.txt"
    check "hidden: --dry-run lists the rule as new" grep -q '^  new     /etc/polkit-1/rules.d/50-origenesis.rules' "$T/h0.txt"
    check "hidden: install --yes" bash "$BIN/install.sh" --yes
    check "hidden: the rule is there (seen through sudo)" hid_has
    check "hidden: the folder is still unreadable for the user" not ls "$HID"
    bash "$BIN/install.sh" --yes > "$T/h1.txt" 2>&1
    check "hidden: install twice: 'nothing to do'" grep -q 'nothing to do' "$T/h1.txt"
    check "hidden: --status (sudo -n works): 6 installed" test "$(bash "$BIN/install.sh" --status | grep -c '^  installed ')" -eq 6
    FAKE_SUDO_N_FAILS=1 bash "$BIN/install.sh" --status > "$T/h2.txt" 2>&1
    check "hidden: --status (sudo -n would ask): the rule is 'hidden'" grep -q '^  hidden    /etc/polkit-1/rules.d/50-origenesis.rules' "$T/h2.txt"
    check "hidden: --status (sudo -n would ask): says how to see it" grep -q 'sudo -v' "$T/h2.txt"
    check "hidden: --status (sudo -n would ask): the others still installed" test "$(grep -c '^  installed ' "$T/h2.txt")" -eq 5
    bash "$BIN/uninstall.sh" --dry-run > "$T/h3.txt" 2>&1
    check "hidden: uninstall lists the rule" grep -q '^  remove  /etc/polkit-1/rules.d/50-origenesis.rules' "$T/h3.txt"
    check "hidden: uninstall --yes" bash "$BIN/uninstall.sh" --yes
    check "hidden: the rule is gone" not hid_has
    check "hidden: --status: 6 missing" test "$(bash "$BIN/install.sh" --status | grep -c '^  missing ')" -eq 6
    # Without a working sudo nothing is guessed: install and uninstall stop.
    export OG_INSTALL_SUDO=false
    bash "$BIN/install.sh" --yes > "$T/h4.txt" 2>&1
    check "hidden, no sudo: install refuses" grep -q 'cannot look into /etc/polkit-1/rules.d' "$T/h4.txt"
    check "hidden, no sudo: uninstall refuses" sh -c "bash '$BIN/uninstall.sh' --yes 2>&1 | grep -q 'cannot look into'"
  ) | tee "$T/hidden.txt"
  FAILS=$((FAILS + $(grep -c '^FAIL' "$T/hidden.txt")))
  chmod 755 "$HID"
fi

# --- origenesis-governor against a fake cpufreq ---
CF="$T/cpufreq"
mkdir -p "$CF/policy0"
echo ondemand > "$CF/policy0/scaling_governor"
export OG_GOVERNOR_CPUFREQ="$CF" OG_GOVERNOR_SAVED="$T/saved"
sh "$BIN/origenesis-governor" start
check "governor start: performance" test "$(cat "$CF/policy0/scaling_governor")" = performance
sh "$BIN/origenesis-governor" start
check "governor start twice: the first value kept" grep -q '^policy0 ondemand$' "$T/saved"
sh "$BIN/origenesis-governor" stop
check "governor stop: back to ondemand" test "$(cat "$CF/policy0/scaling_governor")" = ondemand
check "governor stop: nothing saved left" test ! -e "$T/saved"
check "governor stop twice: fine" sh "$BIN/origenesis-governor" stop
check "governor: unknown word refused" not sh "$BIN/origenesis-governor" fast

rm -rf "$T"
[ -z "${1:-}" ] && rmdir "$BASE" 2> /dev/null
if [ "$FAILS" -gt 0 ]; then
  echo "install_test: $FAILS failed"
  exit 1
fi
echo "install_test: all passed"
