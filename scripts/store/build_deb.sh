#!/usr/bin/env bash
# Builds the M5 Store package of ORIGENESIS (store-deb; SPEC 17; the plan is
# devdocs/store/STORE_PLAN.md section 2).
#
#   scripts/store/build_deb.sh [--no-build] [--version V]
#
#   --no-build   package what build-zero/ holds (scripts/zero/build.sh output)
#   --version V  the package version (default: OG_DEB_VERSION, else VERSION)
#
# Runs on Linux; on Windows inside WSL:
#   wsl -d Ubuntu-24.04 -e bash /mnt/c/path/to/ORIGENESIS/scripts/store/build_deb.sh
# The cross build is scripts/zero/build.sh (needs the device's libraries in
# ~/og-build/sysroot-zero, see scripts/zero/deploy.sh). The tree is staged on
# the Linux file system (~/og-build/deb; /mnt/c would give every file 0777)
# and the package is written to build-deb/<pkg>_<version>_arm64.deb.
#
# The package (STORE_PLAN 2.1) holds only:
#   usr/share/APPLaunch/applications/origenesis.desktop   Exec=bin/origenesis-launch
#   usr/share/APPLaunch/share/images/origenesis_100.png   the launcher icon
#   usr/share/APPLaunch/bin/og_zero, og_camera, og_camera_vc4.yaml
#   usr/share/APPLaunch/bin/origenesis-launch              scripts/zero/launch.sh
#   usr/share/APPLaunch/bin/origenesis-session             scripts/zero/og_session.sh
#   usr/share/APPLaunch/share/origenesis/factory/           Patches Samples Tapes Images Tables Lang
#   usr/share/APPLaunch/share/origenesis/web/               the Web editor's files
#   usr/share/APPLaunch/share/origenesis/fonts/             the fonts and their licenses
#   usr/share/doc/origenesis/                               copyright, third-party licenses
# No maintainer scripts (preinst/postinst/prerm/postrm), no services, nothing
# in /etc or /usr/local, nothing written to a home folder: og_zero makes
# ~/ORIGENESIS itself at its first start (app/first_run.h). Files are root's,
# 0644 (0755 for the four programs), folders 0755.
#
# Maintainer: OG_DEB_MAINTAINER ("Name <address>"), else the first line of
# scripts/store/maintainer.local (not in Git). Without either a placeholder
# is written that the Store's check rejects (an .invalid address).
#
# At the end the package is checked by tests/store_deb_test.sh and, when the
# Store's own scripts are there (OG_STORE_POLICY_DIR, default
# ../reference/packages/.github/scripts next to the source tree), by
# install_path_policy.py and store_meta_policy.py's Maintainer check.
set -euo pipefail
umask 022

SRC=$(cd "$(dirname "$0")/../.." && pwd)
PKG=origenesis
ARCH=arm64
BUILD=1
VERSION=${OG_DEB_VERSION:-}
usage() { echo "usage: scripts/store/build_deb.sh [--no-build] [--version V]" >&2; }
die() { echo "build_deb: $*" >&2; exit 1; }
while [ $# -gt 0 ]; do
  case "$1" in
    --no-build) BUILD=0 ;;
    --version) [ $# -ge 2 ] || { usage; exit 2; }; VERSION=$2; shift ;;
    -h|--help) usage; exit 0 ;;
    *) usage; exit 2 ;;
  esac
  shift
done
[ -n "$VERSION" ] || VERSION=$(tr -d ' \r\n' < "$SRC/VERSION")
[[ "$VERSION" =~ ^[0-9][A-Za-z0-9.+~]*$ ]] || die "not a Debian version without a revision: '$VERSION'"

MAINT=${OG_DEB_MAINTAINER:-}
if [ -z "$MAINT" ] && [ -f "$SRC/scripts/store/maintainer.local" ]; then
  MAINT=$(head -n 1 "$SRC/scripts/store/maintainer.local" | tr -d '\r')
fi
PLACEHOLDER=0
if [ -z "$MAINT" ]; then
  MAINT="ORIGENESIS (maintainer not set) <unset@origenesis.invalid>"
  PLACEHOLDER=1
fi
[[ "$MAINT" =~ ^[^\<\>]+\ \<[^\<\>@\ ]+@[^\<\>\ ]+\>$ ]] || die "Maintainer must look like 'Name <address>'"

for tool in dpkg-deb aarch64-linux-gnu-objdump aarch64-linux-gnu-readelf aarch64-linux-gnu-strip; do
  command -v "$tool" > /dev/null || die "$tool is missing (apt install dpkg-dev binutils-aarch64-linux-gnu)"
done

# 1. The programs (the same cross build as scripts/zero/deploy.sh).
if [ "$BUILD" = 1 ]; then
  # Its own build folder: another source tree (the main checkout) keeps
  # ~/og-build/aarch64 to itself.
  OG_BUILD_DIR=${OG_BUILD_DIR:-$HOME/og-build/aarch64-store} bash "$SRC/scripts/zero/build.sh" og_zero og_camera
fi
for t in og_zero og_camera; do
  [ -f "$SRC/build-zero/$t" ] || die "build-zero/$t is missing (run without --no-build)"
done

# 2. The tree.
STAGE_ROOT=${OG_DEB_STAGE:-$HOME/og-build/deb}
NAME="${PKG}_${VERSION}_${ARCH}"
STAGE="$STAGE_ROOT/$NAME"
mkdir -p "$STAGE_ROOT"
rm -rf -- "${STAGE:?}"   # this script's own staging folder from an earlier run
A="$STAGE/usr/share/APPLaunch"
SHARE="$A/share/origenesis"
DOC="$STAGE/usr/share/doc/$PKG"
install -d -m 0755 "$A/applications" "$A/bin" "$A/share/images" "$SHARE/factory" "$DOC/third_party" "$STAGE/DEBIAN"

# The programs go in stripped (symbols and debug information out; the section
# headers stay: code_pin reads .plt and memlock .eh_frame from /proc/self/exe).
# The unstripped ones are kept per version outside the package and outside
# build-deb/ (OG_DEB_DEBUG_DIR, default build-deb-debug/<version>/), with
# their GNU build ids, for gdb / addr2line on a report from a Store install.
DBG="${OG_DEB_DEBUG_DIR:-$SRC/build-deb-debug}/$VERSION"
mkdir -p "$DBG"
: > "$DBG/BUILD_IDS.txt"
for t in og_zero og_camera; do
  cp -f "$SRC/build-zero/$t" "$DBG/$t"
  aarch64-linux-gnu-strip --strip-all --remove-section=.comment -o "$A/bin/$t" "$SRC/build-zero/$t"
  chmod 0755 "$A/bin/$t"
  id=$(aarch64-linux-gnu-readelf -n "$SRC/build-zero/$t" | sed -n 's/.*Build ID: *//p')
  sid=$(aarch64-linux-gnu-readelf -n "$A/bin/$t" | sed -n 's/.*Build ID: *//p')
  [ "$id" = "$sid" ] || die "$t: the build id changed in strip ('$id' -> '$sid')"
  echo "$t ${id:-none} sha256-stripped $(sha256sum < "$A/bin/$t" | cut -d' ' -f1)" >> "$DBG/BUILD_IDS.txt"
done
install -m 0644 "$SRC/assets/launcher/origenesis_100.png" "$A/share/images/origenesis_100.png"

# Text files go in with LF line ends whatever the checkout has (a Windows
# checkout has CRLF: Git's core.autocrlf), so the package does not depend on
# who built it. tests/store_deb_test.sh compares the same way.
is_text() { case "$1" in *.json|*.js|*.css|*.html|*.txt|*.md|*.yaml) return 0 ;; *) return 1 ;; esac; }
install_text() {  # <from> <to>
  mkdir -p "$(dirname "$2")"
  sed 's/\r$//' "$1" > "$2"
  chmod 0644 "$2"
}
# A folder of the source tree, without hidden files, as 0644 / 0755.
copy_tree() {
  local from="$SRC/$1" to="$2"
  [ -d "$from" ] || die "$1 is missing"
  mkdir -p "$to"
  ( cd "$from" && find . -type f ! -path '*/.*' -print0 ) | while IFS= read -r -d '' f; do
    if is_text "$f"; then install_text "$from/$f" "$to/$f"; else install -D -m 0644 "$from/$f" "$to/$f"; fi
  done
}
copy_tree patches/factory "$SHARE/factory/Patches"
copy_tree assets/samples "$SHARE/factory/Samples"
copy_tree assets/tapes "$SHARE/factory/Tapes"
copy_tree assets/images "$SHARE/factory/Images"
copy_tree assets/tables "$SHARE/factory/Tables"
copy_tree lang "$SHARE/factory/Lang"
copy_tree assets/web "$SHARE/web"
copy_tree assets/fonts "$SHARE/fonts"
# The scripts and the launcher entry (LF already: .gitattributes; made sure).
install_text "$SRC/scripts/zero/og_camera_vc4.yaml" "$A/bin/og_camera_vc4.yaml"
install_text "$SRC/scripts/zero/launch.sh" "$A/bin/origenesis-launch"
install_text "$SRC/scripts/zero/og_session.sh" "$A/bin/origenesis-session"
chmod 0755 "$A/bin/origenesis-launch" "$A/bin/origenesis-session"
install_text "$SRC/scripts/store/origenesis.desktop" "$A/applications/origenesis.desktop"

install_text "$SRC/scripts/store/copyright" "$DOC/copyright"
install_text "$SRC/third_party/miniaudio/LICENSE" "$DOC/third_party/miniaudio.LICENSE"
install_text "$SRC/third_party/qrcodegen/LICENSE" "$DOC/third_party/qrcodegen.LICENSE"
install_text "$SRC/third_party/zxing-cpp/LICENSE" "$DOC/third_party/zxing-cpp.LICENSE"
install_text "$SRC/scripts/store/licenses/nlohmann.LICENSE" "$DOC/third_party/nlohmann.LICENSE"
# stb's two licenses are at the end of each header.
sed 's/\r$//' "$SRC/third_party/stb/stb_truetype.h" |
  sed -n '/^This software is available under 2 licenses/,/^\*\//p' | sed '$d' > "$DOC/third_party/stb.LICENSE"
[ -s "$DOC/third_party/stb.LICENSE" ] || die "stb's license text was not found"
chmod 0644 "$DOC/third_party/stb.LICENSE"
find "$STAGE" -type d -exec chmod 0755 {} +

# 3. DEBIAN/control. Depends from the programs' libraries (sonames).
glibc_need=0; cxx_need=""; sonames=""
for t in og_zero og_camera; do
  f="$A/bin/$t"
  n=$(aarch64-linux-gnu-objdump -T "$f" | grep -oE "GLIBC_[0-9.]+" | sed "s/GLIBC_//" | sort -Vu | tail -n 1)
  glibc_need=$(printf "%s\n%s\n" "$glibc_need" "$n" | sort -V | tail -n 1)
  c=$(aarch64-linux-gnu-objdump -T "$f" | { grep -oE "GLIBCXX_[0-9.]+" || true; } | sed "s/GLIBCXX_//" | sort -Vu | tail -n 1)
  [ -n "$c" ] && cxx_need=$(printf "%s\n%s\n" "${cxx_need:-0}" "$c" | sort -V | tail -n 1)
  sonames="$sonames $(aarch64-linux-gnu-readelf -d "$f" | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p' | tr '\n' ' ')"
done
deps=("libc6 (>= $glibc_need)")
add_dep() { local d; for d in "${deps[@]}"; do [ "$d" = "$1" ] && return 0; done; deps+=("$1"); }
for s in $(printf "%s\n" $sonames | sort -u); do
  case "$s" in
    libc.so.6|libm.so.6|ld-linux-aarch64.so.1) ;;
    libasound.so.2) add_dep "libasound2t64 | libasound2" ;;
    libdbus-1.so.3) add_dep "libdbus-1-3" ;;
    libjpeg.so.62) add_dep "libjpeg62-turbo" ;;
    libcamera.so.0.8|libcamera-base.so.0.8) add_dep "libcamera0.8" ;;
    libgcc_s.so.1) add_dep "libgcc-s1" ;;
    libstdc++.so.6)
      # GLIBCXX 3.4.33 is GCC 14 (the device's), 3.4.32 GCC 13.2, else GCC 12.
      if [ -n "$cxx_need" ] && [ "$(printf "%s\n3.4.33\n" "$cxx_need" | sort -V | head -n 1)" = 3.4.33 ]; then
        add_dep "libstdc++6 (>= 14)"
      elif [ -n "$cxx_need" ] && [ "$(printf "%s\n3.4.32\n" "$cxx_need" | sort -V | head -n 1)" = 3.4.32 ]; then
        add_dep "libstdc++6 (>= 13.2)"
      else
        add_dep "libstdc++6 (>= 12)"
      fi ;;
    *) die "no Debian package known for the library $s (add it to build_deb.sh)" ;;
  esac
done
DEPENDS=$(printf "%s, " "${deps[@]}"); DEPENDS=${DEPENDS%, }
INSTALLED_KB=$(du -sk --exclude=DEBIAN "$STAGE" | cut -f1)
cat > "$STAGE/DEBIAN/control" << EOF
Package: $PKG
Version: $VERSION
Architecture: $ARCH
Section: APPLaunch
Priority: optional
Maintainer: $MAINT
Installed-Size: $INSTALLED_KB
Depends: $DEPENDS
Recommends: pulseaudio-utils, alsa-utils, psmisc
Description: synthesizer for the Cardputer Zero
 ORIGENESIS is a polyphonic synthesizer for the Cardputer Zero with 14 sound
 engines (virtual analog, FM, wavetable, additive, granular, sampler, tape,
 image synthesis and more), modulation, arpeggiator, step sequencer, looper,
 camera and motion control, MIDI and an optional Web editor on the local
 network.
 .
 The user's data (patches, samples, recordings, settings) is kept in
 ~/ORIGENESIS, which the program creates at its first start from the factory
 copy in /usr/share/APPLaunch/share/origenesis. Removing the package leaves
 that folder in place.
EOF
chmod 0644 "$STAGE/DEBIAN/control"

# 4. The package.
OUT="$SRC/build-deb"
mkdir -p "$OUT"
DEB="$OUT/$NAME.deb"
dpkg-deb --root-owner-group -Zxz -b "$STAGE" "$DEB" > /dev/null
echo "package: build-deb/$NAME.deb"
echo "  size $(stat -c %s "$DEB") bytes ($(du -h "$DEB" | cut -f1)), installed ${INSTALLED_KB} KiB," \
  "$(dpkg-deb --fsys-tarfile "$DEB" | tar -t | grep -vc '/$') files"
echo "  Depends: $DEPENDS"
echo "  unstripped programs: ${DBG#"$SRC/"}/ (not in the package)"
[ "$PLACEHOLDER" = 1 ] && echo "  Maintainer: a PLACEHOLDER (set OG_DEB_MAINTAINER or scripts/store/maintainer.local); the Store rejects it" >&2

# 5. Checks: our own, then the Store's scripts when they are there.
bash "$SRC/tests/store_deb_test.sh" "$DEB" "$SRC"
POLICY=${OG_STORE_POLICY_DIR:-$(cd "$SRC/.." && pwd)/reference/packages/.github/scripts}
if [ -f "$POLICY/install_path_policy.py" ] && command -v python3 > /dev/null; then
  # Not in /tmp: WSL may mount a fresh /tmp while its systemd starts.
  tmp=$(mktemp -d "$STAGE_ROOT/check.XXXXXX")
  trap 'rm -rf -- "$tmp"' EXIT   # this script's own temporary folder
  python3 -I "$POLICY/install_path_policy.py" "$PKG" "$DEB" "$tmp/bad.txt"
  if [ -s "$tmp/bad.txt" ]; then
    echo "Store install_path_policy.py: REJECTED" >&2; cat "$tmp/bad.txt" >&2
    exit 1
  fi
  echo "Store install_path_policy.py: no rejected path"
  if [ -f "$POLICY/store_meta_policy.py" ]; then
    mkdir -p "$tmp/meta"
    DEB_MAINTAINER=$(dpkg-deb -f "$DEB" Maintainer) python3 -I "$POLICY/store_meta_policy.py" "$PKG" "$tmp/meta" - "$tmp/meta-errors.txt"
    if grep -i "maintainer" "$tmp/meta-errors.txt" > /dev/null 2>&1; then
      echo "Store store_meta_policy.py (Maintainer): REJECTED" >&2; grep -i "maintainer" "$tmp/meta-errors.txt" >&2
    else
      echo "Store store_meta_policy.py (Maintainer): accepted (the store listing itself is checked from app-builder.json)"
    fi
  fi
else
  echo "the Store's check scripts were not found in $POLICY (skipped)"
fi
