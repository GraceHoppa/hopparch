#!/bin/sh
# Hoppix installer: gets hoppix.c, builds it, puts the game in ~/.local/bin.
#
#   curl -fsSL https://raw.githubusercontent.com/GraceHoppa/hopparch/main/extras/hoppix/install.sh | sh
#
# or, from a clone of the repo: sh extras/hoppix/install.sh (builds the hoppix.c next to it).
# No root, nothing outside your home (Termux: its own $PREFIX/bin). Needs a C
# compiler; run it again to update. HOPPIX_BIN=/some/dir picks another folder.
set -eu

URL=https://raw.githubusercontent.com/GraceHoppa/hopparch/main/extras/hoppix/hoppix.c
termux=
case ${PREFIX:-} in */com.termux/*) termux=1 ;; esac
[ -n "${TERMUX_VERSION:-}" ] && termux=1
if [ -n "$termux" ]; then BIN=${HOPPIX_BIN:-$PREFIX/bin}; else BIN=${HOPPIX_BIN:-$HOME/.local/bin}; fi

say() { printf 'hoppix: %s\n' "$*"; }
die() { printf 'hoppix: %s\n' "$*" >&2; exit 1; }

# All the work is in main, run from the very last line: if the download breaks
# off halfway, sh has only read function definitions and does nothing.
main() {
    cc=
    for c in "${CC:-}" cc gcc clang; do
        if [ -n "$c" ] && command -v "$c" >/dev/null 2>&1; then cc=$c; break; fi
    done
    if [ -z "$cc" ]; then
        # Termux first: it has apt-get too, but no sudo
        if [ -n "$termux" ]; then hint="pkg install clang"
        elif [ "$(uname -s 2>/dev/null)" = Darwin ]; then hint="xcode-select --install"
        elif command -v pacman >/dev/null 2>&1; then hint="sudo pacman -S --needed gcc"
        elif command -v apt-get >/dev/null 2>&1; then hint="sudo apt install gcc"
        elif command -v dnf >/dev/null 2>&1; then hint="sudo dnf install gcc"
        elif command -v zypper >/dev/null 2>&1; then hint="sudo zypper install gcc"
        elif command -v apk >/dev/null 2>&1; then hint="sudo apk add gcc musl-dev"
        elif command -v xbps-install >/dev/null 2>&1; then hint="sudo xbps-install gcc"
        elif command -v emerge >/dev/null 2>&1; then hint="sudo emerge sys-devel/gcc"
        elif command -v nix-shell >/dev/null 2>&1; then hint="nix-shell -p gcc, then run this inside it"
        elif command -v pkg >/dev/null 2>&1; then hint="pkg install llvm (as root)"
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
        elif command -v fetch >/dev/null 2>&1; then fetch -qo "$tmp/hoppix.c" "$URL"
        else die "needs curl, wget or fetch to download"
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
        *)
            say "play:  $BIN/hoppix"
            say "($BIN is not in your PATH. fish: fish_add_path $BIN"
            say " bash/zsh: echo 'export PATH=\"$BIN:\$PATH\"' >> ~/.bashrc  (or ~/.zshrc), then open a new terminal)"
            ;;
    esac
}

main "$@"
