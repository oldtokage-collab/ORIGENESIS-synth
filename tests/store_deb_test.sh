#!/usr/bin/env bash
# Checks a Store package made by scripts/store/build_deb.sh (store-deb;
# STORE_PLAN 2.1, 2.3). Linux (WSL) with dpkg-deb.
#
#   tests/store_deb_test.sh build-deb/origenesis_<version>_arm64.deb [source-tree]
#
# - the control fields (Package, Architecture, Section, Version = file name,
#   Maintainer, Depends) and no maintainer scripts at all;
# - every path inside usr/share/APPLaunch/ or usr/share/doc/origenesis/:
#   nothing in /etc, /usr/local, no systemd units, no links, no setuid,
#   no device files; root owns everything; 0755 for the four programs and the
#   folders, 0644 for everything else;
# - the shared launcher folders carry only names of ours (bin/og_*,
#   bin/origenesis-*, share/images/origenesis*, applications/origenesis*,
#   share/origenesis/);
# - the launcher entry: Exec=bin/origenesis-launch (no arguments), an
#   executable there, Icon resolves, Terminal=false;
# - the programs are aarch64; the wrapper finds origenesis-session;
# - the factory copy, web files and fonts are there and (with the source
#   tree) match it file for file.
# Prints "FAIL <what>" for each problem; exits 1 when there was one.
set -uo pipefail
DEB=${1:?usage: tests/store_deb_test.sh <deb> [source-tree]}
SRC=${2:-}
FAILS=0
fail() { echo "FAIL $*"; FAILS=$((FAILS + 1)); }
ok() { echo "ok   $*"; }

[ -f "$DEB" ] || { echo "FAIL no such file: $DEB"; exit 1; }
WORK=$(mktemp -d)
trap 'rm -rf -- "$WORK"' EXIT   # the test's own temporary folder

field() { dpkg-deb -f "$DEB" "$1" 2>/dev/null; }
PKG=$(field Package); VER=$(field Version); ARCH=$(field Architecture)
[ "$PKG" = origenesis ] && ok "Package: $PKG" || fail "Package is '$PKG'"
[ "$ARCH" = arm64 ] && ok "Architecture: $ARCH" || fail "Architecture is '$ARCH'"
[ "$(field Section)" = APPLaunch ] && ok "Section: APPLaunch" || fail "Section is '$(field Section)'"
[ "$(basename "$DEB")" = "${PKG}_${VER}_${ARCH}.deb" ] && ok "file name matches $VER" ||
  fail "file name $(basename "$DEB") is not ${PKG}_${VER}_${ARCH}.deb"
MAINT=$(field Maintainer)
if [ -z "$MAINT" ]; then fail "no Maintainer"
elif [[ "$MAINT" == *".invalid>"* || "$MAINT" == *"@example."* || "$MAINT" == *"@m5stack.com"* ]]; then
  echo "warn Maintainer is a placeholder: $MAINT"
else ok "Maintainer set"; fi
DEPS=$(field Depends)
for d in "libc6 (>=" libasound2 libdbus-1-3 libjpeg62-turbo libcamera0.8 "libstdc++6"; do
  [[ "$DEPS" == *"$d"* ]] && ok "Depends has $d" || fail "Depends lacks $d ($DEPS)"
done

dpkg-deb -e "$DEB" "$WORK/ctrl" 2>/dev/null || fail "control archive unreadable"
for s in preinst postinst prerm postrm config triggers; do
  [ -e "$WORK/ctrl/$s" ] && fail "maintainer script $s is in the package"
done
ok "control files: $(ls "$WORK/ctrl" | tr '\n' ' ')"

# The listing: "perms owner/group size date time ./path".
dpkg-deb -c "$DEB" > "$WORK/list.txt" || fail "cannot list the package"
while read -r perms owner _ _ _ path rest; do
  path=${path#./}; path=${path%/}
  [ -n "$path" ] || continue
  [ "$owner" = root/root ] || fail "$path is owned by $owner"
  case "$perms" in
    l*) fail "$path is a link ($rest)"; continue ;;
    b*|c*|p*|s*) fail "$path is a device or special file"; continue ;;
  esac
  [[ "$perms" =~ ^[-d].{2}[sS] || "$perms" =~ ^[-d].{5}[sS] ]] && fail "$path is setuid/setgid"
  case "$path" in
    usr|usr/share|usr/share/doc|usr/share/APPLaunch|usr/share/APPLaunch/*|usr/share/doc/origenesis|usr/share/doc/origenesis/*) ;;
    *) fail "$path is outside usr/share/APPLaunch and usr/share/doc/origenesis" ;;
  esac
  case "$path" in
    *.service|*.socket|*.timer|*.path|*.mount) fail "$path is a systemd unit" ;;
  esac
  if [[ "$perms" == d* ]]; then
    [ "$perms" = drwxr-xr-x ] || fail "folder $path is $perms"
  else
    case "$path" in
      usr/share/APPLaunch/bin/og_zero|usr/share/APPLaunch/bin/og_camera|usr/share/APPLaunch/bin/origenesis-launch|usr/share/APPLaunch/bin/origenesis-session)
        [ "$perms" = -rwxr-xr-x ] || fail "program $path is $perms" ;;
      *) [ "$perms" = -rw-r--r-- ] || fail "file $path is $perms" ;;
    esac
  fi
  case "$path" in
    usr/share/APPLaunch/bin/*)
      n=${path#usr/share/APPLaunch/bin/}
      [[ "$n" == og_* || "$n" == origenesis-* ]] || fail "bin/$n does not carry our name" ;;
    usr/share/APPLaunch/applications/*)
      n=${path#usr/share/APPLaunch/applications/}
      [[ "$n" == origenesis*.desktop ]] || fail "applications/$n is not ours" ;;
    usr/share/APPLaunch/share/images/*)
      n=${path#usr/share/APPLaunch/share/images/}
      [[ "$n" == origenesis* ]] || fail "share/images/$n is not ours" ;;
    usr/share/APPLaunch/share/*)
      n=${path#usr/share/APPLaunch/share/}; n=${n%%/*}
      [[ "$n" == origenesis || "$n" == images ]] || fail "share/$n is not ours" ;;
    usr/share/APPLaunch/*)
      n=${path#usr/share/APPLaunch/}; n=${n%%/*}
      [[ "$n" == bin || "$n" == applications || "$n" == share ]] || fail "APPLaunch/$n is not a launcher folder" ;;
  esac
  case "${path##*/}" in .*) fail "$path is a hidden file" ;; esac
done < "$WORK/list.txt"
ok "$(grep -vc '/$' "$WORK/list.txt") files checked for place, owner and mode"

dpkg-deb -x "$DEB" "$WORK/root" || fail "cannot unpack"
R="$WORK/root"
A="$R/usr/share/APPLaunch"
for f in applications/origenesis.desktop share/images/origenesis_100.png bin/og_zero bin/og_camera \
         bin/og_camera_vc4.yaml bin/origenesis-launch bin/origenesis-session \
         share/origenesis/factory/Lang/en.json share/origenesis/web/index.html \
         share/origenesis/fonts/JetBrainsMono-Regular.ttf share/origenesis/fonts/NotoSansJP-Regular.otf; do
  [ -f "$A/$f" ] || fail "missing $f"
done
for d in Patches Samples Tapes Images Tables Lang; do
  [ -d "$A/share/origenesis/factory/$d" ] || fail "missing factory/$d"
done
ls "$A/share/origenesis/factory/Patches/"*.json > /dev/null 2>&1 || fail "no factory patch"
[ -f "$R/usr/share/doc/origenesis/copyright" ] || fail "missing usr/share/doc/origenesis/copyright"
ok "the expected files are there"

D="$A/applications/origenesis.desktop"
exec_line=$(sed -n 's/^Exec=//p' "$D" | tr -d '\r')
icon_line=$(sed -n 's/^Icon=//p' "$D" | tr -d '\r')
[ "$exec_line" = bin/origenesis-launch ] && ok "Exec=$exec_line" || fail "Exec is '$exec_line'"
[[ "$exec_line" == *" "* ]] && fail "Exec has arguments (the launcher does not split them)"
[ -x "$A/$exec_line" ] || fail "Exec does not name an executable in the package"
[ -f "$A/$icon_line" ] && ok "Icon=$icon_line" || fail "Icon '$icon_line' is not in the package"
grep -qx "Terminal=false" "$D" || fail "Terminal is not false"
grep -qx "Name=ORIGENESIS" "$D" || fail "Name is not ORIGENESIS"
[ "$(ls "$A/applications" | wc -l)" = 1 ] || fail "more than one launcher entry"

for t in og_zero og_camera; do
  m=$(od -An -tu2 -j18 -N2 "$A/bin/$t" | tr -d ' ')
  [ "$(head -c 4 "$A/bin/$t" | od -An -c | tr -d ' ')" = 177ELF ] && [ "$m" = 183 ] &&
    ok "$t is an aarch64 program" || fail "$t is not an aarch64 ELF (machine $m)"
  # Stripped, but with the section headers og_zero reads from itself
  # (platform/zero/code_pin.cpp .plt, memlock.cpp .eh_frame).
  # v0.99.37: no folder or name of the PC that built it.
  p=$(strings -a "$A/bin/$t" | grep -E "/home/|/mnt/|/Users/" | head -3)
  [ -z "$p" ] && ok "$t names no folder of the build PC" || fail "$t names a folder of the build PC: $p"
  if command -v aarch64-linux-gnu-readelf > /dev/null; then
    s=$(aarch64-linux-gnu-readelf -SW "$A/bin/$t")
    if grep -qE '\] \.(symtab|debug_[a-z]+) ' <<< "$s"; then fail "$t is not stripped"; else ok "$t is stripped"; fi
    if [ "$t" = og_zero ]; then
      grep -qE '\] \.plt ' <<< "$s" && grep -qE '\] \.eh_frame ' <<< "$s" ||
        fail "og_zero has lost .plt or .eh_frame (code_pin / memlock need them)"
    fi
  fi
done
grep -q 'origenesis-session' "$A/bin/origenesis-launch" || fail "the wrapper does not look for origenesis-session"
grep -q '"\$DIR/og_zero"' "$A/bin/origenesis-launch" || fail "the wrapper does not start \$DIR/og_zero"
bash -n "$A/bin/origenesis-launch" || fail "origenesis-launch: syntax"
bash -n "$A/bin/origenesis-session" || fail "origenesis-session: syntax"

while IFS= read -r -d '' f; do
  grep -q $'\r' "$f" && fail "${f#"$R"/} has CR line ends"
done < <(find "$R" -type f \( -name '*.json' -o -name '*.js' -o -name '*.css' -o -name '*.html' -o -name '*.txt' \
           -o -name '*.yaml' -o -name '*.desktop' -o -name 'origenesis-*' -o -name '*LICENSE' -o -name copyright \) -print0)
ok "text files checked for LF line ends"

if [ -n "$SRC" ]; then
  # Hashes of a folder's files, text files with their CRs taken out (a Windows
  # checkout has CRLF; build_deb.sh packages LF).
  tree_hashes() {
    (cd "$1" && find . -type f ! -path '*/.*' | sort | while IFS= read -r f; do
      case "$f" in
        *.json|*.js|*.css|*.html|*.txt|*.md|*.yaml) h=$(sed 's/\r$//' "$f" | sha256sum | cut -d' ' -f1) ;;
        *) h=$(sha256sum < "$f" | cut -d' ' -f1) ;;
      esac
      echo "$h $f"
    done)
  }
  same_tree() {  # <source folder> <package folder>
    local a b
    a=$(tree_hashes "$SRC/$1")
    b=$(tree_hashes "$A/share/origenesis/$2")
    if [ "$a" = "$b" ]; then
      ok "$2 = $1 ($(echo "$a" | wc -l) files)"
    elif [ "$(echo "$a" | cut -d' ' -f2-)" = "$(echo "$b" | cut -d' ' -f2-)" ]; then
      fail "$2 differs from $1 in content"
    else
      fail "$2 does not hold the files of $1"
    fi
  }
  same_tree patches/factory factory/Patches
  same_tree assets/samples factory/Samples
  same_tree assets/tapes factory/Tapes
  same_tree assets/images factory/Images
  same_tree assets/tables factory/Tables
  same_tree lang factory/Lang
  same_tree assets/web web
  same_tree assets/fonts fonts
  sed 's/\r$//' "$SRC/scripts/zero/launch.sh" | cmp -s - "$A/bin/origenesis-launch" || fail "origenesis-launch is not scripts/zero/launch.sh"
  sed 's/\r$//' "$SRC/scripts/zero/og_session.sh" | cmp -s - "$A/bin/origenesis-session" || fail "origenesis-session is not scripts/zero/og_session.sh"
fi

if [ "$FAILS" -gt 0 ]; then echo "store_deb_test: $FAILS problem(s)"; exit 1; fi
echo "store_deb_test: all checks passed"
