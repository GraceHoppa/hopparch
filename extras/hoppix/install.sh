#!/bin/sh
# Hoppix installer: gets hoppix.c, builds it, puts the game in ~/.local/bin.
#
#   curl -fsSL https://raw.githubusercontent.com/GraceHoppa/hopparch/main/extras/hoppix/install.sh | sh
#
# or, from a clone of the repo: sh extras/hoppix/install.sh (builds the hoppix.c next to it).
# No root, nothing outside your home. Needs a C compiler; run it again to update.
# HOPPIX_BIN=/some/dir picks another install folder.
set -eu

URL=https://raw.githubusercontent.com/GraceHoppa/hopparch/main/extras/hoppix/hoppix.c
BIN=${HOPPIX_BIN:-$HOME/.local/bin}

say() { printf 'hoppix: %s\n' "$*"; }
die() { printf 'hoppix: %s\n' "$*" >&2; exit 1; }

cc=
for c in "${CC:-}" cc gcc clang; do
    if [ -n "$c" ] && command -v "$c" >/dev/null 2>&1; then cc=$c; break; fi
done
if [ -z "$cc" ]; then
    if command -v pacman >/dev/null 2>&1; then hint="sudo pacman -S --needed gcc"
    elif command -v apt-get >/dev/null 2>&1; then hint="sudo apt install gcc"
    elif command -v dnf >/dev/null 2>&1; then hint="sudo dnf install gcc"
    else hint="install gcc or clang"
    fi
    die "no C compiler found. Get one, then run this again:  $hint"
fi

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

# run from a file that sits next to hoppix.c (a clone): build that one
here=$(dirname "$0")
case $0 in
    *install.sh) [ -f "$here/hoppix.c" ] && src=$here/hoppix.c ;;
esac
if [ -n "${src:-}" ]; then
    say "building $src"
    cp "$src" "$tmp/hoppix.c"
else
    say "downloading hoppix.c"
    if command -v curl >/dev/null 2>&1; then curl -fsSL "$URL" -o "$tmp/hoppix.c"
    elif command -v wget >/dev/null 2>&1; then wget -qO "$tmp/hoppix.c" "$URL"
    else die "needs curl or wget to download"
    fi
fi

say "compiling with $cc"
"$cc" -std=c11 -O2 -o "$tmp/hoppix" "$tmp/hoppix.c" || die "the build failed (output above)"
"$tmp/hoppix" --version >/dev/null || die "it built but doesn't run"

mkdir -p "$BIN"
cp "$tmp/hoppix" "$BIN/.hoppix.new"
chmod 755 "$BIN/.hoppix.new"
mv -f "$BIN/.hoppix.new" "$BIN/hoppix"
say "installed $BIN/hoppix ($("$BIN/hoppix" --version))"
case ":$PATH:" in
    *":$BIN:"*) say "play:  hoppix" ;;
    *) say "play:  $BIN/hoppix   ($BIN is not in your PATH)" ;;
esac
